# CLAUDE.md

Follow [AGENTS.md](./AGENTS.md). That file is the source of truth for
every assistant (Claude, Copilot, Cursor, Codex, Gemini, Grok, …).

**Prime rule:** never commit to `main`. Always create a `git worktree`
on a feature branch, commit and push from the worktree, and merge into
`main` with a pull request. Direct commits to `main` are prohibited.
