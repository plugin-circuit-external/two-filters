/*
    What the editor (ui.wasm) and the engine (module.wasm) exchange. The original's editor and
   engine talk through two queues, Engine::mainToAudio and Engine::audioToUi. The port carries
   exactly these.

    Of the kit's frames (wclap_juce/protocol.h) it uses hello, when a page opens, and resize. Its
   own:

        toAudio  UI -> module   u32 count, count * MainToAudioMsg
        toUi     module -> UI   u32 count, count * AudioToUIMsg
        file     both           a file of the user's folder (presets, settings), see
   wclap_juce/file_sync.h ready    module -> UI   no payload: after the last file when a page has
   opened

    Messages are written field by field. Their pointers all point to names, which go along as text.
*/

#pragma once

#include "engine/engine.h"

#include <wclap_juce/file_sync.h>
#include <wclap_juce/protocol.h>

#include <algorithm>
#include <cstring>
#include <string>

namespace baconpaul::twofilters::web
{
namespace proto = juce::webclap::protocol;

using ToAudio = Engine::MainToAudioMsg;
using ToUi = Engine::AudioToUIMsg;

enum Frame : uint8_t
{
    toAudio = proto::firstPluginType,
    toUi,
    file,
    ready
};

/** Where the original keeps its settings and the user's presets. */
inline juce::File getUserFolder()
{
    return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
        .getChildFile("BaconPaul")
        .getChildFile("Two Filters");
}

//==============================================================================
/** The names messages point to. The engine copies one when it takes the message out of the queue.
 */
struct Names
{
    static constexpr size_t length{256}; // Patch::name

    const char *keep(const std::string &name)
    {
        auto &entry = entries[next];
        next = (next + 1) % std::size(entries);
        std::memset(entry, 0, length);
        std::memcpy(entry, name.data(), std::min(name.size(), length - 1));
        return entry;
    }

    char entries[128][length]{};
    size_t next{0};
};

inline void putName(proto::Writer &w, const char *name)
{
    const auto size = name ? strnlen(name, Names::length - 1) : 0;
    w.u32((uint32_t)size);
    w.put(name, size);
}

inline std::string getName(proto::Reader &r)
{
    const auto size = r.get<uint32_t>();
    if (!r.ok || size >= Names::length || !r.has(size))
    {
        r.ok = false;
        return {};
    }
    std::string name(reinterpret_cast<const char *>(r.p), size);
    r.p += size;
    return name;
}

//==============================================================================
inline void put(proto::Writer &w, const ToAudio &m)
{
    w.u32(m.action);
    w.u32(m.paramId);
    w.f32(m.value);
    for (auto v : m.uintValues)
        w.u32(v);
    putName(w, m.action == ToAudio::SEND_PATCH_NAME ? m.uiManagedPointer : nullptr);
}

inline ToAudio getToAudio(proto::Reader &r, Names &names)
{
    ToAudio m{(ToAudio::Action)r.get<uint32_t>()};
    m.paramId = r.get<uint32_t>();
    m.value = r.get<float>();
    for (auto &v : m.uintValues)
        v = r.get<uint32_t>();
    const auto name = getName(r);
    if (m.action == ToAudio::SEND_PATCH_NAME)
        m.uiManagedPointer = names.keep(name);
    return m;
}

inline void put(proto::Writer &w, const ToUi &m)
{
    w.u32(m.action);
    w.u32(m.paramId);
    w.f32(m.value);
    w.f32(m.value2);
    for (auto v : m.uintValues)
        w.u32(v);
    putName(w, m.action == ToUi::SET_PATCH_NAME ? m.patchNamePointer : nullptr);
}

inline ToUi getToUi(proto::Reader &r, Names &names)
{
    ToUi m{(ToUi::Action)r.get<uint32_t>()};
    m.paramId = r.get<uint32_t>();
    m.value = r.get<float>();
    m.value2 = r.get<float>();
    for (auto &v : m.uintValues)
        v = r.get<uint32_t>();
    const auto name = getName(r);
    if (m.action == ToUi::SET_PATCH_NAME)
        m.patchNamePointer = names.keep(name);
    return m;
}

/** Puts the number of messages into a frame that began with u32(0). */
inline void setCount(proto::Writer &w, uint32_t count)
{
    std::memcpy(w.bytes.data() + 4, &count, sizeof(count));
}
} // namespace baconpaul::twofilters::web
