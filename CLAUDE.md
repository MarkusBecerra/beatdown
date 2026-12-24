# beatdown

Read `ARCHITECTURE.md` first: it has the repository map, the design ideas and the conventions. Each directory's `README.md` covers its files; update it in the same PR when they change.

## How we work

Based on https://code.claude.com/docs/en/best-practices.

1. For a change that spans several files or has open questions, agree the plan first: interview the user, or write it down, before editing.
2. Settle how the change will be checked before writing it. A bug fix starts with a test that fails for the reported reason.
3. While working, run the single relevant test file. Before committing, run every check below and report the command and its result, not just "tests pass".
4. For a change to conversion or the command line, also run the built binary on a real file and look at the output.
5. Before opening a PR, run `/code-review` on the branch. Fix the Important findings, or say why one is wrong, then rerun the checks. It reads `REVIEW.md` from `main`.
6. When the user corrects the same thing twice, propose a line for this file. When a line here no longer changes what anyone does, propose removing it.

## Commands

```
git submodule update --init                              # once
./external/vcpkg/bootstrap-vcpkg.sh -disableMetrics      # once
cmake --preset default            # the first run builds FFmpeg and is slow
cmake --build --preset default
ctest --preset default            # everything
build/default/beatdown_tests "*M4A*"   # only tests whose name matches
```

CI runs the same build and tests on Linux, macOS and Windows. A local pass covers one of the three, so check CI before calling a platform-dependent change done.
