# The Blender model

The rack in the plug-in window is a Cycles render of this model (Blender 5.1).

    Blender -b -P build_patch_rack.py -- --ui         # builds patch_rack_ui.blend for the plug-in window
    Blender -b patch_rack_ui.blend -P make_ui_assets.py
    python3 slice_ui_assets.py ..                      # writes ../resource/pbr_*.png and ../source/layout.h

The `--ui` build differs from the product stills: every MOD label sits beside its jack, the small lettering is
27% larger (it is read on a screen), and the colours follow the reference photo: near-black ebony case,
brushed-metal knob caps and LEDs dim enough to stay saturated. The window's images are rendered at 2.5x its
size in points (2800 pixels for 1120 points), so they stay sharp up to 200% on a 4K screen.

`build_patch_rack.py` builds the whole scene from code: wood case, panel, the six modules, the master section,
the studio around it and simulated cables (`-- --render` renders the product stills). `make_ui_assets.py` renders,
through a long lens looking square-on at the panel: the panel without cables, every LED lit, the toggles flipped,
the knobs at 64 angles (only the knob bands) and one plug of each colour on a shadow catcher; it also writes
`_src/meta.json` with where every jack, knob and LED lands in the image. `check_labels.py` lists panel labels a
cable or plug covers; `post.py` is the finishing pass for the stills (bloom, vignette, grain).

The reference images named in `build_patch_rack.py` were used for layout and mood while modelling and are not
part of this repository. The panel text uses Arial from macOS (`/System/Library/Fonts/Supplemental`).
