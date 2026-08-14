Follow AGENTS.md. That file is the source of truth.

Prime rule: never commit to `main`. Always use a git worktree on a
feature branch, commit and push from the worktree, and merge into
`main` via pull request. Direct commits to `main` are prohibited.
