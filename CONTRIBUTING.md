# Contributing

## Workflow

1. Create a branch from `main`: `git switch -c feature/short-description`.
2. Write or update a test first (see `tests/`), then the code.
3. Build with warnings as errors and run all tests:
   ```sh
   cmake --preset debug && cmake --build --preset debug && ctest --preset debug
   ```
4. For changes to threading or networking code, also run the sanitizer presets
   (`asan`, `tsan`).
5. Open a pull request; CI must be green before merging.

Commit messages follow [Conventional Commits](https://www.conventionalcommits.org/):
`feat: ...`, `fix: ...`, `test: ...`, `docs: ...`, `build: ...`, `refactor: ...`.

## Coding conventions

- C11 + POSIX.1-2008, no compiler extensions (`CMAKE_C_EXTENSIONS OFF`).
- Public symbols are prefixed `sa_` (types `sa_xxx`, macros/constants `SA_XXX`);
  file-local helpers are `static` and unprefixed.
- Every fallible function returns `sa_status` and is marked `SA_NODISCARD`.
- No allocation sized by untrusted input; use the limits in `common/types.h`.
- Headers have include guards, include what they use and document their API.
- Format with `clang-format -i` (style in `.clang-format`).
