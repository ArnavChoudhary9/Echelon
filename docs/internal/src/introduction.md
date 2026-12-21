# Echelon Internals

This book is for **people working on Echelon itself**. People *using* the
engine should read the **User Guide** (`docs/guide`).

What lives here:

- **[Board](board.md)**: what's done, what's in progress, what's next, and
  known bugs. Keep it current; it's the single source of truth for status.
- **[PRD](prd.md)**: the original product goals and phased plan.
- **[Architecture Map](architecture.md)**: which module owns what, and the
  boundaries that must not be crossed.
- **[Best Practices](best-practices.md)**: coding and build conventions.
- **Engineering Notes**: non-obvious code. Workarounds, ordering
  constraints, driver quirks, "why is this here?" answers. If you spend more
  than an hour on something surprising, write it down here.

API-level documentation belongs in the code (Doxygen comments), not here.

## Building this book

```bash
mdbook serve docs/internal      # live preview at http://localhost:3000
mdbook build docs/internal      # static HTML in docs/internal/book/
```
