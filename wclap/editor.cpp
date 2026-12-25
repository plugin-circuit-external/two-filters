/*
    Two Filters' editor as ui.wasm.

    The original editor talks to the engine through two queues. Here both queues end in this file:
   what the editor puts into the one goes to the module, what the module sends goes into the other,
   see frames.h.

    The editor reads its settings and the user's presets when it is constructed, so it is created
   once the module has sent them.

    The exports at the end are called from webclap-ui.js.
*/

#include <emscripten.h>

#include <juce_gui_basics/juce_gui_basics.h>
#include <wclap_juce/editor.h>

#include "frames.h"
#include "ui/plugin-editor.h"
#include "WebFonts.h"

#include <map>
#include <memory>

EM_JS(void, wclap_js_send, (const void *data, int size), {
    const host = Module["webclapHost"];
    if (host && host.send)
        host.send(HEAPU8.slice(data, data + size));
});

namespace
{
using namespace baconpaul::twofilters;
using namespace baconpaul::twofilters::web;

void send(const proto::Writer &w) { wclap_js_send(w.bytes.data(), (int)w.bytes.size()); }

//==============================================================================
// The clap_host the editor sees. The module asks the real one to flush whenever something arrives
// there.
const clap_host_params hostParams{[](const clap_host *, clap_param_rescan_flags) {},
                                  [](const clap_host *, clap_id, clap_param_clear_flags) {},
                                  [](const clap_host *) {}};

const clap_host pageHost{CLAP_VERSION,
                         nullptr,
                         "WebCLAP",
                         "",
                         "",
                         "",
                         [](const clap_host *, const char *id) -> const void *
                         { return strcmp(id, CLAP_EXT_PARAMS) == 0 ? &hostParams : nullptr; },
                         [](const clap_host *) {},
                         [](const clap_host *) {},
                         [](const clap_host *) {}};

//==============================================================================
/*
    The two queues. The module answers a few frames later, so what it says about something the user
   has changed since is old: that is left out, and once the user has stopped the editor asks for
   everything again.
*/
struct Bridge
{
    static constexpr double quietMs{250};

    void sendEdits(double now)
    {
        proto::Writer w(toAudio);
        w.u32(0);
        uint32_t count{0};
        while (auto m = mainToAudio.pop())
        {
            if (!isReady)
                continue; // the defaults, until the module has answered
            put(w, *m);
            ++count;

            if (const auto id = keyOf(*m); id != 0)
                edits[id] = {now, *m};
        }
        if (askAgainAt > 0 && now > askAgainAt)
        {
            askAgainAt = 0;
            put(w, {ToAudio::REQUEST_REFRESH});
            ++count;
        }
        if (count > 0)
        {
            setCount(w, count);
            send(w);
        }
    }

    void receive(proto::Reader &r, double now)
    {
        const auto count = r.get<uint32_t>();
        for (uint32_t i = 0; i < count; ++i)
        {
            const auto m = getToUi(r, names);
            if (!r.ok)
                break;
            if (isOld(m, now))
                askAgainAt = now + quietMs;
            else
                audioToUi.push(m);
        }
    }

    Engine::audioToUIQueue_t audioToUi;
    Engine::mainToAudioQueue_T mainToAudio;
    bool isReady{false};

  private:
    struct Edit
    {
        double time{-quietMs};
        ToAudio message{};
    };

    static constexpr uint64_t filterKey{1ull << 32}, nameKey{2ull << 32};

    static uint64_t keyOf(const ToAudio &m)
    {
        switch (m.action)
        {
        case ToAudio::SET_PARAM:
        case ToAudio::SET_PARAM_WITHOUT_NOTIFYING:
            return m.paramId;
        case ToAudio::SET_FILTER_MODEL:
            return filterKey | m.paramId;
        case ToAudio::SEND_PATCH_NAME:
            return nameKey;
        default:
            return 0;
        }
    }

    bool isOld(const ToUi &m, double now) const
    {
        const auto key = m.action == ToUi::UPDATE_PARAM         ? m.paramId
                         : m.action == ToUi::SEND_FILTER_CONFIG ? filterKey | m.paramId
                         : m.action == ToUi::SET_PATCH_NAME     ? nameKey
                                                                : 0;
        const auto edit = edits.find(key);
        if (key == 0 || edit == edits.end() || now - edit->second.time > quietMs)
            return false;
        const auto &mine = edit->second.message;
        if (m.action == ToUi::UPDATE_PARAM)
            return m.value != mine.value;
        if (m.action == ToUi::SEND_FILTER_CONFIG)
            return !std::equal(std::begin(m.uintValues), std::end(m.uintValues),
                               std::begin(mine.uintValues));
        return false; // the engine has the name already when it sends one, and there is only one
                      // source
    }

    Names names;
    std::map<uint64_t, Edit> edits;
    double askAgainAt{0};
};

//==============================================================================
/** The plugin window. The original's sizes itself to the editor's zoom, this does the same for the
 * page. */
struct Window : juce::Component
{
    explicit Window(Bridge &bridge) : editor(bridge.audioToUi, bridge.mainToAudio, &pageHost)
    {
        addAndMakeVisible(editor);
        editor.setBounds(0, 0, edWidth, edHeight);
        editor.onZoomChanged = [this](float zoom)
        { setSize(juce::roundToInt(edWidth * zoom), juce::roundToInt(edHeight * zoom)); };
        editor.onZoomChanged(editor.zoomFactor);
    }

    ui::PluginEditor editor;
};

struct App
{
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> juce;
    Bridge bridge;
    std::unique_ptr<wclap_juce::FileSync> files;
    std::unique_ptr<Window> window;
    int width{0}, height{0};
    double pixelRatio{1}, time{0}, startTime{-1}, helloTime{0};
};

App *app = nullptr;

void sendHello()
{
    proto::Writer w(proto::hello);
    w.u32(proto::version);
    send(w);
}

void followSize()
{
    if (app->window->getWidth() == app->width && app->window->getHeight() == app->height)
        return;

    app->width = app->window->getWidth();
    app->height = app->window->getHeight();
    proto::Writer w(proto::resize);
    w.u32((uint32_t)app->width);
    w.u32((uint32_t)app->height);
    send(w);
}

void createWindow()
{
    app->window = std::make_unique<Window>(app->bridge);
    juce::webclap::setDesktop(app->window->getWidth(), app->window->getHeight(), app->pixelRatio);
    app->window->addToDesktop(0);
    app->window->setVisible(true);
    app->window->editor.visibilityChanged(); // takes the keyboard focus, now that it is showing
    followSize();
}
} // namespace

extern "C"
{
    EMSCRIPTEN_KEEPALIVE void wclap_ui_set_screen(int width, int height)
    {
        juce::webclap::setScreenSize(width, height);
    }

    EMSCRIPTEN_KEEPALIVE int wclap_ui_init(double pixelRatio)
    {
        if (app != nullptr)
            return 1;

        app = new App();
        app->pixelRatio = pixelRatio;

        juce::webclap::registerFont(WebFonts::DejaVuSans_ttf, (size_t)WebFonts::DejaVuSans_ttfSize,
                                    true);
        juce::webclap::registerFont(WebFonts::DejaVuSansBold_ttf,
                                    (size_t)WebFonts::DejaVuSansBold_ttfSize);
        juce::webclap::setDesktop(16, 16, pixelRatio);

        app->juce = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
        app->files = std::make_unique<wclap_juce::FileSync>(getUserFolder());
        sendHello();
        return 1;
    }

    /** Returns the number of dirty rectangles to copy to the canvas. */
    EMSCRIPTEN_KEEPALIVE int wclap_ui_frame(double timeMs)
    {
        if (app == nullptr)
            return 0;

        app->time = timeMs;
        if (app->startTime < 0)
            app->startTime = app->helloTime = timeMs;

        if (!app->bridge.isReady && timeMs - app->helloTime > 1000)
        {
            app->helloTime = timeMs;
            sendHello(); // the host may have started the module after the page
        }

        // Without an answer from the module after a second, it shows the defaults
        if (app->window == nullptr && (app->bridge.isReady || timeMs - app->startTime > 1000))
            createWindow();

        const auto changed = juce::webclap::tick(timeMs);
        app->bridge.sendEdits(timeMs);

        if (app->window != nullptr)
        {
            followSize();
            if (app->bridge.isReady)
                app->files->sendChanges(
                    [](const std::vector<uint8_t> &contents)
                    {
                        proto::Writer w(file);
                        w.put(contents.data(), contents.size());
                        send(w);
                    },
                    4 << 20);
        }

        return changed ? (int)juce::webclap::getDirtyRects().size() : 0;
    }

    EMSCRIPTEN_KEEPALIVE void wclap_ui_set_desktop(int width, int height, double pixelRatio)
    {
        if (app != nullptr)
            app->pixelRatio = pixelRatio;

        juce::webclap::setDesktop(width, height, pixelRatio);
    }

    EMSCRIPTEN_KEEPALIVE const uint8_t *wclap_ui_framebuffer()
    {
        return juce::webclap::getFramebuffer();
    }
    EMSCRIPTEN_KEEPALIVE int wclap_ui_framebuffer_width()
    {
        return juce::webclap::getFramebufferWidth();
    }
    EMSCRIPTEN_KEEPALIVE int wclap_ui_framebuffer_height()
    {
        return juce::webclap::getFramebufferHeight();
    }

    /** x, y, width, height per rectangle, physical pixels. */
    EMSCRIPTEN_KEEPALIVE const int *wclap_ui_dirty_rects()
    {
        return reinterpret_cast<const int *>(juce::webclap::getDirtyRects().data());
    }

    EMSCRIPTEN_KEEPALIVE void wclap_ui_mouse(int type, float x, float y, int buttons, int modifiers)
    {
        juce::webclap::mouse((juce::webclap::MouseEventType)type, x, y, buttons, modifiers);
    }

    EMSCRIPTEN_KEEPALIVE int wclap_ui_wheel(float x, float y, float deltaX, float deltaY,
                                            int isSmooth, int modifiers)
    {
        return juce::webclap::wheel(x, y, deltaX, deltaY, isSmooth != 0, modifiers) ? 1 : 0;
    }

    EMSCRIPTEN_KEEPALIVE int wclap_ui_key(int isDown, int keyCode, int textCharacter, int modifiers)
    {
        return juce::webclap::key(isDown != 0, keyCode, (juce::juce_wchar)textCharacter, modifiers)
                   ? 1
                   : 0;
    }

    EMSCRIPTEN_KEEPALIVE void wclap_ui_focus(int hasFocus) { juce::webclap::focus(hasFocus != 0); }

    EMSCRIPTEN_KEEPALIVE void wclap_ui_clipboard(const char *utf8)
    {
        juce::webclap::setClipboardText(juce::String::fromUTF8(utf8));
    }

    /** A frame from the module (relayed by the host). */
    EMSCRIPTEN_KEEPALIVE void wclap_ui_receive(const uint8_t *data, int size)
    {
        if (app == nullptr)
            return;

        proto::Reader r(data, (size_t)size);
        const auto type = r.get<uint8_t>();
        r.get<uint8_t>();
        r.get<uint16_t>();
        if (!r.ok)
            return;

        if (type == file)
        {
            app->files->receive(r.p, (size_t)(r.end - r.p));
        }
        else if (type == toUi)
        {
            app->bridge.receive(r, app->time);
        }
        else if (type == ready && !app->bridge.isReady)
        {
            app->bridge.isReady = true;
            if (app->window != nullptr) // it came late: the settings and presets weren't there yet
            {
                app->window.reset();
                createWindow();
            }
        }
    }
}
