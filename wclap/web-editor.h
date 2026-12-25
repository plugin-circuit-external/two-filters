/*
    Takes the editor's place in module.wasm. The editor itself runs in the page (ui.wasm, see
   editor.cpp). This class puts what the page sends into the engine's queue and sends the engine's
   answers to the page, see frames.h.

    It also keeps the plugin working while the host runs no audio, or runs everything on one thread
   as web pages do: see ownsEngine() and settle().

    Everything runs on the main thread unless it says otherwise. The structure follows Six Sines'
   port.
*/

#pragma once

#include "frames.h"

#include <clap/clap.h>
#include <clap/ext/draft/webview.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <map>
#include <set>
#include <thread>
#include <utility>
#include <vector>

namespace baconpaul::twofilters::web
{
struct WebEditor
{
    static constexpr uint32_t updateHz{60};
    static constexpr auto stoppedAfter = std::chrono::milliseconds(300);

    explicit WebEditor(Engine &e) : engine(e) { held.reserve(1024); }

    void init(const clap_host *h)
    {
        host = h;
        auto ext = [h](const char *id) { return h->get_extension(h, id); };
        hostWebview = static_cast<const clap_host_webview *>(ext(CLAP_EXT_WEBVIEW));
        hostGui = static_cast<const clap_host_gui *>(ext(CLAP_EXT_GUI));
        hostTimer = static_cast<const clap_host_timer_support *>(ext(CLAP_EXT_TIMER_SUPPORT));
        hostParams = static_cast<const clap_host_params *>(ext(CLAP_EXT_PARAMS));
        hostState = static_cast<const clap_host_state *>(ext(CLAP_EXT_STATE));
    }

    //==============================================================================
    // [audio-thread]
    void startProcessing() { audioThread = std::this_thread::get_id(); }

    // [audio-thread] before a block
    void beginProcess(const clap_output_events *out)
    {
        audioThread.store(std::this_thread::get_id(), std::memory_order_relaxed);
        sendHeld(out);
    }

    // [audio-thread] after a block. True about 60 times a second while an open page depends on
    // on_main_thread for its updates.
    bool endProcess(uint32_t frames)
    {
        blocks.fetch_add(1, std::memory_order_relaxed);
        if (!needsCallbacks.load(std::memory_order_relaxed))
            return false;
        framesSinceCallback += frames;
        if (framesSinceCallback * updateHz < engine.sampleRate)
            return false;
        framesSinceCallback = 0;
        return true;
    }

    // [active ? audio-thread : main-thread] params.flush, after its input events. Returns whether
    // the page needs an update.
    bool flush(const clap_output_events *out, bool isActive)
    {
        sendHeld(out);
        const bool noAudio = !isActive || stoppedAt.load() == blocks.load();
        if (noAudio)
            settle();
        engine.processUIQueue(out);
        if (noAudio)
            settle();
        if (engine.doFullRefresh)
            engine.processUIQueue(out);
        return needsCallbacks.load(std::memory_order_relaxed);
    }

    //==============================================================================
    /** Whether no audio thread can use the engine during this call: the plugin is inactive, or this
     * is the audio thread. */
    bool ownsEngine(bool isActive) const
    {
        return !isActive || audioThread.load() == std::this_thread::get_id();
    }

    /** Does now what the engine would do at the next block. Only with ownsEngine(). What the host
       has to hear about waits for the next block or flush. */
    void drain()
    {
        const clap_output_events collect{
            this, [](const clap_output_events *list, const clap_event_header *event)
            {
                auto &events = static_cast<WebEditor *>(list->ctx)->held;
                Held h{};
                if (event->size > sizeof(h) || events.size() == events.capacity())
                    return false;
                std::memcpy(&h, event, event->size);
                events.push_back(h);
                return true;
            }};
        engine.processUIQueue(&collect);
        if (engine.doFullRefresh)
            engine.processUIQueue(&collect);
    }

    //==============================================================================
    /** From a host timer or on_main_thread. */
    void update()
    {
        watchAudio();
        if (!pageOpen)
            return;

        if (filesPending && files.sendChanges(sendFile(), 1 << 20))
        {
            filesPending = false;
            send(proto::Writer(ready));
        }

        // Every message is a value: only the last one of its kind goes out
        std::map<uint64_t, ToUi> latest;
        while (auto m = engine.audioToUi.pop())
        {
            if (m->action == ToUi::DO_PARAM_RESCAN) // Engine::onMainThread has told the host
                continue;
            const auto id =
                m->action == ToUi::SET_PATCH_DIRTY_STATE ? 0 : m->paramId; // there it is the value
            latest[((uint64_t)m->action << 32) | id] = *m;
        }
        if (!latest.empty())
        {
            proto::Writer w(toUi);
            w.u32((uint32_t)latest.size());
            for (const auto &[key, m] : latest)
                put(w, m);
            send(w);
        }

        // After a preset was loaded the engine tells everything at the next block or flush
        if (engine.doFullRefresh && hostParams)
            hostParams->request_flush(host);
        if (filesPending)
            host->request_callback(host);
    }

    bool receive(const void *data, uint32_t size)
    {
        proto::Reader r(data, size);
        const auto type = r.get<uint8_t>();
        r.get<uint8_t>();
        r.get<uint16_t>();
        if (!r.ok || !hostWebview)
            return false;

        watchAudio();

        switch (type)
        {
        case proto::hello:
            open();
            break;

        case toAudio:
        {
            const auto count = r.get<uint32_t>();
            bool changed{false};
            for (uint32_t i = 0; i < count; ++i)
            {
                const auto m = getToAudio(r, names);
                if (!r.ok)
                    break;
                if (!isValid(m))
                    continue;
                engine.mainToAudio.push(m);
                if (m.action == ToAudio::BEGIN_EDIT)
                    gestures.insert(m.paramId);
                else if (m.action == ToAudio::END_EDIT)
                    gestures.erase(m.paramId);
                // The host hears of an automatable parameter's edits as parameter events
                changed = changed || m.action == ToAudio::SET_FILTER_MODEL ||
                          m.action == ToAudio::SEND_PATCH_NAME ||
                          m.action == ToAudio::SET_PARAM_WITHOUT_NOTIFYING ||
                          (m.action == ToAudio::SET_PARAM &&
                           !(engine.patch.paramMap.at(m.paramId)->meta.flags &
                             CLAP_PARAM_IS_AUTOMATABLE));
            }
            if (hostParams)
                hostParams->request_flush(host);
            if (changed && hostState)
                hostState->mark_dirty(host);
            break;
        }

        case file:
            files.receive(r.p, (size_t)(r.end - r.p));
            break;

        case proto::resize:
        {
            const auto w = r.get<uint32_t>();
            const auto h = r.get<uint32_t>();
            if (r.ok && w > 0 && h > 0 && (w != width || h != height))
            {
                width = w;
                height = h;
                if (hostGui)
                    hostGui->request_resize(host, w, h);
            }
            break;
        }

        default:
            break;
        }
        return true;
    }

    /** The host has closed the page. */
    void close()
    {
        if (!std::exchange(pageOpen, false))
            return;
        needsCallbacks = false;
        filesPending = false;
        if (timerId != CLAP_INVALID_ID)
            hostTimer->unregister_timer(host, std::exchange(timerId, CLAP_INVALID_ID));
        for (const auto id : std::exchange(gestures, {}))
            engine.mainToAudio.push({ToAudio::END_EDIT, id});
        engine.mainToAudio.push({ToAudio::EDITOR_ATTACH_DETATCH, false});
        if (hostParams)
            hostParams->request_flush(host);
    }

    bool isTimer(clap_id id) const { return id == timerId; }

    uint32_t width{edWidth}, height{edHeight};

  private:
    union Held
    {
        clap_event_header header;
        clap_event_param_value value;
        clap_event_param_gesture gesture;
    };

    void open()
    {
        while (engine.audioToUi.pop()) // the page asks for the current values
            ;
        pageOpen = true;
        files.forget();
        filesPending = true;
        if (timerId == CLAP_INVALID_ID &&
            (!hostTimer || !hostTimer->register_timer(host, 1000 / updateHz, &timerId)))
        {
            timerId = CLAP_INVALID_ID;
            needsCallbacks = true;
        }
        update();
    }

    /** Whether the engine can take the message: it doesn't check anything itself. */
    bool isValid(const ToAudio &m) const
    {
        switch (m.action)
        {
        case ToAudio::SET_PARAM:
        case ToAudio::SET_PARAM_WITHOUT_NOTIFYING:
        case ToAudio::BEGIN_EDIT:
        case ToAudio::END_EDIT:
            return std::isfinite(m.value) &&
                   engine.patch.paramMap.find(m.paramId) != engine.patch.paramMap.end();
        case ToAudio::SET_FILTER_MODEL:
            return m.paramId < numFilters;
        default:
            return m.action <= ToAudio::SEND_PREP_FOR_STREAM;
        }
    }

    /** Remembers the last block once no other has come for a while. */
    void watchAudio()
    {
        const auto now = std::chrono::steady_clock::now();
        const auto count = blocks.load();
        if (count != seenBlocks)
        {
            seenBlocks = count;
            seenAt = now;
        }
        else if (now - seenAt > stoppedAfter)
        {
            stoppedAt = count;
        }
    }

    // [active ? audio-thread : main-thread] The engine moves parameters to their new values during
    // the next blocks. Without any, they take them at once: or a saved state and a reopened editor
    // would have the old ones.
    void settle()
    {
        engine.lagHandler.instantlySnap();
        for (auto &p : engine.paramLagSet)
        {
            p.lag.snapToTarget();
            p.value = p.lag.v;
        }
        engine.paramLagSet.removeAll();
    }

    void sendHeld(const clap_output_events *out)
    {
        for (const auto &event : held)
            out->try_push(out, &event.header);
        held.clear();
    }

    void send(const proto::Writer &w)
    {
        hostWebview->send(host, w.bytes.data(), (uint32_t)w.bytes.size());
    }

    wclap_juce::FileSync::Send sendFile()
    {
        return [this](const std::vector<uint8_t> &contents)
        {
            proto::Writer w(file);
            w.put(contents.data(), contents.size());
            send(w);
        };
    }

    Engine &engine;
    const clap_host *host{nullptr};
    const clap_host_webview *hostWebview{nullptr};
    const clap_host_gui *hostGui{nullptr};
    const clap_host_timer_support *hostTimer{nullptr};
    const clap_host_params *hostParams{nullptr};
    const clap_host_state *hostState{nullptr};

    wclap_juce::FileSync files{getUserFolder()};
    Names names;
    std::set<uint32_t> gestures;
    bool pageOpen{false}, filesPending{false};
    clap_id timerId{CLAP_INVALID_ID};

    std::vector<Held> held; // belongs to whoever has the engine
    std::atomic<bool> needsCallbacks{false};
    double framesSinceCallback{0}; // audio thread
    std::atomic<std::thread::id> audioThread{};

    std::atomic<uint32_t> blocks{1}, stoppedAt{0};
    uint32_t seenBlocks{0};
    std::chrono::steady_clock::time_point seenAt{};
};
} // namespace baconpaul::twofilters::web
