# r3ui - agent notes

`include/r3ui/view.h` and `src/view.cpp` are the whole library.

## How a view is hosted

- There is no `bqui` hook for "run when a signal changes", and the widget
  and modifier API is the stable surface, so `View::widget()` uses
  `modifier::onDraw` with the setup as its parameter (mapped to a
  `shared_ptr<Forward const>`). The draw function publishes to the slot the
  pass reads, requests a frame and draws nothing.
- The draw function can run more than once for one setup (whenever the
  window draws that render tree, and for an introspection snapshot, which
  calls the same draw), so `publish` compares the pointer with the last one
  it published. The mapped pointer is `cache()`d: a `Map` calls its
  function on every evaluate, so without the cache each re-evaluation of
  the widget (a resize, a sibling's layout) would make a new pointer and
  render a frame for an unchanged setup. The pointer now changes only when
  the setup signal reports a change.
- The slot starts with an empty setup, so a frame rendered before the first
  window draw shows the default background alone. Skipping that render
  instead would show an undefined new target, and publishing earlier would
  evaluate the signal outside the window's context.
- `onDraw` runs while the window draws its widgets, which `RenderHandle`
  guarantees is before the render callback of the same frame, so a frame
  never shows a setup older than the widget tree.

## Traps

- `ViewState` owns the `RenderHandle` and is declared last so its
  destructor stops the callbacks before the pass goes; the callbacks hold a
  raw `ViewState*` for that reason. The widget's draw function holds a
  `weak_ptr`, as the widget can outlive the `View`.
- The release callback frees the pass's GPU objects when `App::run()` ends;
  a `View` must outlive the run of the app showing it.
- There is no test target: a view needs a window, and the setup signal's
  behaviour is tested through `r3::Driver` in `r3test` and `animviewtest`.
  `r3app` and `animview` are the manual checks.
