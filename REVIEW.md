# Code review rules

Read by `/code-review`. Project facts live in `ARCHITECTURE.md`; this file only says what to report.

## Important

Report as Important only what would break behaviour, lose or leak data, or fail in production. In this repo that includes:

- Any path that can overwrite, truncate or delete a source file, or leave an unverified or partial file under its final name.
- A way to skip or weaken verification, or a tolerance changed without a measurement behind it.
- A conversion failure that isn't reported, or that still exits as success.
- Shared state touched from worker threads without a guard, including a libsndfile open outside the process-wide lock.
- Undefined behaviour: lifetime, out-of-bounds, signed overflow, or a leak of a C library handle on an error path.
- Paths or text that go through the platform's narrow encoding instead of `path_to_utf8` / `path_from_utf8`.
- Code that works on only some of macOS, Windows and Linux, or an OS difference handled outside `src/core/platform/`.
- New behaviour with no `TEST_CASE` that would fail without it.

A README made false by the change is a nit.

## Evidence

Each finding names the file and line, and the input or state that triggers the failure. Read the code that a claim depends on; don't infer behaviour from a name. If you can't describe a failure, leave the finding out.

## Skip

- Style and formatting, and anything CI already fails on (build, tests).
- `external/vcpkg/`, which is a pinned submodule.
- Requests for more abstraction, options or defensive checks with no failing case behind them.
- At most five nits per review.
