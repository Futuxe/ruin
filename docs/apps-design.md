# Application support plan for Ruin 0.3

A rewrite of a desktop client needs a way to reuse native windowing, media, storage and networking libraries. The [Rust FFI guide](https://doc.rust-lang.org/nomicon/ffi.html) describes explicit bindings at this boundary. [Blood's repository](https://github.com/anomalyco/blood) includes native UI, HTTP and SQL libraries. Ruin will start with a small checked call interface and separately selected adapters. A platform library can cost much more than the program that calls it.

## Compiler

- Accept `extern fn window(title: str) -> bool;` at declaration scope. Resolve it to a C11 function with an `rj_native_` prefix. The user supplies trusted C translation units by name at build time. Never load code, run a dependency resolver or assume compiler flags from imports.
- Support scalar arguments and return values, input strings, and named mutable `bytes` or `buffer` parameters. Pass a borrowed array as a pointer and a u64 element count. A Ruin function can forward the borrow and change elements. It cannot return or store the pointer, assign to the array or enqueue it. Index checks always use the supplied capacity. Allow aliasing, preserve argument evaluation order and avoid restrict assumptions.
- Native code must respect lengths, lifetimes and string immutability. Disallow pointer-like returns. Generate matching C declarations and compile the adapter against them. A trusted adapter can still violate the contract. No automatic thread creation, foreign calls or additional ABI dependencies in ordinary builds.
- Include bounded byte operations. Validate offsets without wrapping. Prefer bulk library operations and explicit counts over per-element calls.

## Applications

Start with a local message journal. Put event handling, validation, channel selection, query policy and view updates in Ruin. Use GTK for native controls and SQLite for local persistence. Bound the visible message count and input size. Block while idle and keep GUI dependencies separate from console apps. Treat platform integrations as optional and test each supported environment explicitly.

## Verification

Run the existing compiler tests on Windows, Linux and macOS. Cover bad ABI declarations and definitions, dead imports, nested borrows, aliasing, short buffers and native call ordering. Exercise the desktop application on Linux under a virtual display. Measure launch, idle CPU, peak RSS and file size independently of build time. Validate observable work before comparing timings. Record exactly what is included and any limitations. Cross-language performance depends on the application and its libraries.
