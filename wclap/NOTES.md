# Two Filters

A WCLAP port of [Two Filters](https://github.com/baconpaul/two-filters) by Paul Walker (BaconPaul), release v1.0.0. It is not an
official build. The original's own code is under the MIT licence. The built plugin also has sst-basic-blocks and sst-filters, under
the GPL-3.0 or later, and JUCE, under the AGPL-3.0: all of it in the editor, in the engine's half juce_core, for the user's files.

Build: `scripts/build-port.sh ../two-filters` in `circuit-forge`, with the submodules listed in `.github/workflows/wclap.yml`.
The original's JUCE isn't needed.

## How it works

The original is written directly for CLAP. Its editor and its engine talk through two queues of messages. `module.wasm` has the
plugin without its editor, `ui.wasm` the unchanged editor, and the queues' messages go between them as frames:

- `frames.h`: the frames
- `web-editor.h`: takes the editor's place in the module
- `editor.cpp`: takes the engine's place in the page
- `plugininfra.cpp`, `shim/`: what sst-plugininfra asks the system for, and headers that the original's CMake makes

## What works

`check-port.sh` passes. Tried by script in the kit's test page, in Chromium, WebKit and Firefox:

- every knob, switch and step, the filter curve, the menus, typing a value, double click for the default
- the factory presets, loading a preset from a file, saving one, also after reopening the editor
- skin, zoom, graphics and filter configuration after reopening the editor
- loading a state with the editor open, automation by the host, the meters and the step display
- with the audio halted after playing: edits, presets, files, loading a state, reopening the editor
- dragging a knob while the host saves the state again and again

The editor was compared with pictures that the unchanged original drew natively (`doc/TF.png` shows an older version).

The sound was compared with the unchanged original, built natively for ARM and for Intel: the 23 factory presets and all 207
filter configurations. Most renders are identical to the bit, and the presets differ by -100 dB or less from one of the two, except
"Hats or Claves You Decide" with -74 dB. The 12 configurations of the Tri-pole filter differ more, by about as much as the original's
own ARM and Intel builds differ from each other.

The cause is `_mm_rsqrt_ps`/`_mm_rsqrt_ss`, a rough approximation that ARM and Intel calculate differently; simde calculates it
exactly in WebAssembly. The Tri-pole filter uses it inside its feedback, the noise generator as a gain. With exact `rsqrt` and
`rcp`, musl's maths and denormals kept, the native original is identical to the module in all 230 renders.

## What doesn't

- Presets and settings are only kept between sessions if the host gives the plugin a folder (not tested). The original keeps them
  in the documents folder.
- There is no way to delete a preset, as in the original, where one deletes the file.
- Saving or loading a preset under a name that is in the list replaces that preset without asking.
- Names lose the characters a file can't have and are cut after 240 bytes. The downloaded file's name also loses `#` and `,`.
- The parameter menu has no entries from the host (`clap.context-menu`).

As in the original: "Reset to Init" sets both filters to "None", while a new instance starts with a lowpass, and the star for an
edited preset goes away when the host saves the state.

Not tested: the page in a native host, long sessions, touch.

## What was changed

- `plugin-clap.cpp`: with `TWOFILTERS_WEB_EDITOR` the web editor replaces the JUCE one. A host may run everything on one thread,
  as a page without shared memory does. Then saving and loading a state don't wait for the audio thread.
- `configuration.h`: `TWOFILTERS_NO_LOG`, for the module: the original writes to the console on the audio thread.
- `preset-manager.cpp`: loading a file that isn't a preset changes nothing. It reset everything before.
- `filter-panel.cpp`: with `TWOFILTERS_NO_THREADS` the curve is computed in the editor's timer and not in a thread.
- `plugin-editor.cpp`: in a page, "Load Patch" adds the file to the user's presets and "Save Patch" asks for a name, adds the
  preset and downloads it.

The engine, the parameters and the state are unchanged.
