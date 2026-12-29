# Looperlative Chorus — LV2 plugin

![Lv2Chorus pedal](modgui/screenshot-lv2chorus.png)

An analogue-voiced LV2 chorus. Mono in, stereo out.

One modulated delay line, read by left and right in counter-phase. That is where
the stereo width comes from — the two outputs are never the same signal, so
**summing them to mono partially cancels the effect**. Feed both outputs
somewhere, or the pedal will sound thinner than it is.

Two builds come out of this directory:

| | |
|---|---|
| `make` | native x86 bundle in `lv2chorus.lv2/`, for testing on the desktop |
| `./build-mod.sh` | aarch64 bundle, packaged as `lv2chorus-lv2-aarch64.tar.gz` for the LoopPad MOD device |

## Building for the MOD device

```sh
./build-mod.sh                      # build, verify, write the tarball
./build-mod.sh --deploy root@HOST   # ...and install it on a running device
```

The tarball unpacks into `/data/mod/lv2`:

```sh
scp lv2chorus-lv2-aarch64.tar.gz root@HOST:/tmp/
ssh root@HOST 'mkdir -p /data/mod/lv2 && gzip -dc /tmp/lv2chorus-lv2-aarch64.tar.gz | tar xf - -C /data/mod/lv2'
ssh root@HOST '/etc/init.d/S65modhost restart && /etc/init.d/S66modui restart'
```

Note the separate `gzip -dc`: the device runs **BusyBox tar, which has no `-z`**,
so the obvious `tar xzf` fails there. Untarring over the top is also deliberate —
never `rm -rf` the target, because mod-ui writes user presets into
`/data/mod/lv2` as new bundles and wiping it would destroy them.

**Restart `mod-host` before `mod-ui`.** `S66modui` refuses to start while
mod-host is down, and each builds its lilv world once at process start, so
neither picks up a new bundle without a restart.

### Why `/data/mod/lv2` and not the image

It is the only writable directory in `LV2_PATH` — both `S65modhost` and
`S66modui` export `LV2_PATH="/usr/lib/lv2:/data/mod/lv2"`. A pedal put there can
be replaced without reflashing and survives an A/B upgrade.

### The toolchain

`build-mod.sh` links through the LoopPad rootfs compiler
(`Buildroot/build/output/host/bin/aarch64-buildroot-linux-gnu-g++`), not a
generic `aarch64-linux-gnu-g++`, so the `.so` is ABI-identical to the image by
construction. Set `LOOPPAD_ROOT` if the tree is not at `~/Sources/LoopPad_Unified`.
It needs the rootfs to have been built at least once.

The finished `.so` needs only `libc`, `libm`, `libgcc_s` and `libstdc++`, all of
which are in the image.

## The MOD pedal UI

`modgui.ttl` plus `modgui/` give mod-ui a real pedal instead of generic sliders —
without them mod-ui renders a plain slider list, which is the state 126 of the
bundles already on the device are in.

**The GUI is image-free** apart from the footswitch, which is mod-ui's own shared
asset at `/resources/pedals/footswitch.png`. The pedal body and the three knobs
are CSS gradients. That is deliberate: no pedal art is copied
from another plugin.

It works because mod-ui's control widget honours a `mod-widget-rotation`
attribute (`modgui.js`, `getAndSetSize`): with it set, mod-ui skips the filmstrip
sprite entirely and applies a CSS `transform: rotate()`, sweeping −135° to +135°.
**Without that attribute a knob with no `background-image` never initialises** —
mod-ui waits forever to measure a sprite that does not exist.

Two Mustache variables matter in the stylesheet:

- `{{{cns}}}` — a per-plugin class suffix, so two plugins' stylesheets cannot
  collide. It must appear on the pedal class in *both* the CSS and the icon HTML.
- `{{{ns}}}` — the query string that points `/resources/...` at *this* bundle.
  A bare `/resources/...` path with no `{{{ns}}}` falls through to mod-ui's
  shared assets, which is what the footswitch wants.

`modgui.ttl` reaches the host through a second `rdfs:seeAlso` in `manifest.ttl`,
kept as a separate statement so a host that cannot parse the MOD vocabulary still
finds the plugin.

### Regenerating the screenshot and thumbnail

```sh
make images     # or: python3 tools/make-modgui-images.py
```

Those two PNGs are only what mod-ui shows in the plugin browser, which cannot run
CSS. They are generated so their geometry can be kept in step with the
stylesheet. If they go missing mod-ui falls back to its own default pedal image,
so a stale one is cosmetic, never a broken plugin.

## Controls

| Port | Range | Default | |
|---|---|---|---|
| Rate | 0.1 – 9 Hz | 1 Hz | LFO speed. Logarithmic — on a linear knob almost the whole sweep sits in the last quarter. |
| Depth | 0 – 100 % | 70 % | Sweep width, up to ±2.5 ms around a 4.5 ms base delay. |
| Mix | 0 – 100 % | 50 % | Dry/wet. At 0 both sides are dry and there is no stereo width. |

## Testing

```sh
make test      # offline DSP checks against the native build
make verify    # load the native bundle with lilv and check it
```

`make test` dlopens the native `.so` and drives the real LV2 entry points, so it
exercises the shipped code path rather than a copy of the maths. `make verify`
(and the same check inside `build-mod.sh`) loads the bundle through **lilv** —
the same library mod-host and mod-ui each build a world from at process start.
That is the check that matters: a bundle lilv cannot read does not appear in the
plugin browser at all, with no error and no log line.

## Notes on the port

Changes made while porting to the MOD environment:

- **Controls are in real units.** Rate was a bare 0–1 knob mapped internally to
  0.1–9 Hz; it is now 0.1–9 Hz directly, and Depth and Mix are percentages. The
  LFO range is unchanged, but the **Rate default moved from 4.55 Hz to 1 Hz** —
  the old default was just the midpoint of the normalised knob, which is a fast
  warble rather than a usable chorus at noon.
- **Fixed the delay interpolation.** The read position is *write head − delay*,
  so the two run in opposite directions; the original code took the
  interpolation weight from the fractional part of the delay, which inverted it
  and put the energy on the wrong sample. `make test` pins this numerically.
- **One delay line instead of two.** The left and right buffers were written
  identical values every sample, so half the memory did nothing.
- Added `lv2:hardRTCapable`, `mod:brand` / `mod:label`, port units and
  `pprops:logarithmic` on Rate.

## The plugin URI

```
http://looperlative.com/plugins/chorus
```

Re-URIed from the original `http://lv2plugins.com/lv2chorus`, a domain nobody
here controls. LV2 URIs are identifiers and are never fetched over the network,
so the `plugins/` path does not have to resolve to anything — it just leaves room
for siblings under the same namespace.

**Do not change it again once a pedalboard references it.** A pedalboard stores
the URI of every plugin it contains, so changing it orphans them: the board loads
with the pedal silently missing rather than with an error.

It appears in five places, and all five must agree or the plugin will not load:
`manifest.ttl` (twice — the plugin and the modgui `seeAlso`), `lv2chorus.ttl`,
`modgui.ttl`, and `PLUGIN_URI` in `lv2chorus.cpp`. `tools/verify-bundle.py` and
`tools/test-dsp.c` both assert on it, so a half-finished rename fails the build
rather than shipping.

## Building without the LoopPad system tree

`build-mod.sh` makes the version that runs on the LoopPad. It needs the LoopPad
system's own build tree, which is not public. To build for an ordinary Linux
computer you only need a C/C++ compiler and the LV2 headers (`lv2-dev` on Debian
and Ubuntu):

```sh
make
```

### For 64-bit ARM Linux

Ubuntu's own ARM cross-compiler works (tested on Ubuntu 24.04):

```sh
sudo apt install make g++-aarch64-linux-gnu lv2-dev
make clean
make CC=aarch64-linux-gnu-gcc CXX=aarch64-linux-gnu-g++
```

This replaces any PC build in `lv2chorus.lv2/`. Copy that directory to `~/.lv2/`
on the ARM computer. Built on Ubuntu 24.04, the plugin needs glibc 2.17 or newer
there. It has not been tried on a LoopPad; `build-mod.sh` is still the way to
build for that.

## License

Copyright (C) 2026 Robert Amstadt

This program is free software: you can redistribute it and/or modify it under
the terms of version 3 of the GNU General Public License, as published by the
Free Software Foundation. It comes with NO WARRANTY. See [LICENSE](LICENSE).

On the device the pedal uses the footswitch picture that ships with
[MOD Audio's mod-ui](https://github.com/mod-audio/mod-ui). It is not part of
this repository.
