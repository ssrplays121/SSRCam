# Contributing to SSRCam

Thank you for contributing to **SSRCam**!

## Branching Model

- **`dev`**: All feature branches and bug fixes target `dev` via Pull Requests.
- **`main`**: Protected release branch updated from `dev` when ready to cut a release.

## Commit Convention

We use [Conventional Commits](https://www.conventionalcommits.org/) enforced by `commitlint` in CI:

- `feat:` — new feature (triggers a minor release)
- `fix:` — bug fix (triggers a patch release)
- `perf:` — performance improvement
- `refactor:`, `docs:`, `build:`, `ci:`, `test:`, `chore:`

## Local Checks Before Opening a PR

1. Build with strict warnings:

   ```bash
   cmake -S . -B build -G Ninja -DSSRCAM_WARNINGS_AS_ERRORS=ON -DSSRCAM_BUILD_TESTS=ON
   cmake --build build -j
   ```

2. Run unit tests:

   ```bash
   ctest --test-dir build --output-on-failure -V
   ```

3. Run formatting & static analysis:

   ```bash
   bash scripts/lint.sh   # or pwsh -File scripts/lint.ps1
   ```
