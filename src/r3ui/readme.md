# r3ui

`r3ui` shows `r3` scenes in `bqui` windows. It depends on both; neither
depends on it. It is the usual way to put `r3` in a window: the app describes
its scene as `r3::Content` and never touches a pass or a `RenderHandle`.

## Views

An **`r3ui::View`** draws a forward setup signal (`r3::forward`, see the `r3`
readme) with a `ForwardPass` in a `bqui` render view. `widget()` is the
widget to put in a window. The setup signal is evaluated in that window's
own signal context, so toggles, ghost lists and other structural changes
driven by `bq` inputs reach the view the same way any widget's inputs do;
each new setup is published to the pass and a frame is requested.

`ViewOptions::beforeFrame` runs at each frame's time before the pass renders,
for per-frame work such as applying a `PlaybackControl`; it returns whether
another frame should follow. Without it the view renders only when its setup
changes or `requestFrame()` is called, which is what a change made through a
source (a dragged camera) needs.

Show one view's widget in one window only: the setup's signal state belongs
to the context that evaluates it.

`r3app` (`src/r3app`) is the small example: a fixed scene and a camera source
that a drag sets, followed by `requestFrame()`. `animview` (`src/animview`)
is the large one: its scene is a `Content` with marks, shadow and ghost
toggles driven by inputs, and a playback applied in `beforeFrame`.

For internals, see `AGENTS.md` in this directory.
