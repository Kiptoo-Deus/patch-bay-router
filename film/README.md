# The demo film

Recorded from the real plug-in, without a DAW: `film_host` loads the built VST3, plays `music.f32` through its
processor one video frame (1/30 s) at a time, sends the window's parameter edits to the processor and the
processor's LED and meter levels back to the window (as a DAW would), drives the window with the mouse moves in
`script.txt`, and pipes 1920 x 1080 frames to ffmpeg.

    python3 film/make_music.py 200          # the dry music, synthesized (no samples)
    cmake --build build --target film_host
    build/bin/film_host build/VST3/Release/PatchBayRouter.vst3 film/script.txt film/music.f32 film/out/patch-bay-router-demo.mp4

`hero.jpg` is a still of the Blender model (blender/). Needs ffmpeg on the PATH.
