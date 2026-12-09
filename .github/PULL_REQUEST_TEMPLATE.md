## What this changes

<!-- One or two sentences. Why, not only what. -->

## Documentation used

<!-- For PPS-compatible behaviour: the public QNX documentation page, or "the documentation is silent" and the new open question. -->

## Tests

<!-- Test IDs added or changed. How you ran them (make host sim test asan, QNX 8.0 guest, ...). Counts only; no performance comparisons of QNX software. -->

## Checklist

- [ ] No QNX source, headers, libraries, binaries or images are included (clean-room rule in CONTRIBUTING.md)
- [ ] `make host sim test asan` passes
- [ ] docs/PPS-COMPAT.md updated if compatible behaviour changed
- [ ] Commits are small, with imperative subjects, and signed off (`git commit -s`)
