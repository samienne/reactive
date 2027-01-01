# btl

`btl` is the project's foundation of small, header-only C++17 utilities used by
every other library: `optional`, tuple manipulation (map/reduce/reverse/head/
tail/…), `cloneOnCopy`, a `future`/`async` toolkit, `typelist`, `reduce`,
shared-ownership helpers, and a `pmr` allocator and containers over the
standard memory resources, plus a resource that counts allocations.

A future fails with `BrokenPromise` when every copy of its promise is destroyed
without fulfilling it.

It has no dependencies of its own and is meant to stay a grab-bag of
general-purpose primitives — nothing UI- or graphics-specific belongs here.

See `AGENTS.md` for the pieces worth knowing about before editing.
