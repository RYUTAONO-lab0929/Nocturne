# Nocturne autonomous loop — one iteration

Restart: in Claude Code, from the repo root, run `/loop` with the contents of docs/MASTER_PLAN.md (or: `/loop Continue Nocturne development per .claude/loop.md`).

1. **Recover**: read docs/MASTER_PLAN.md, project/status.json, project/progress.md, project/blockers.md;
   `gh issue list --state open --limit 200`, `gh pr list`, `gh run list --limit 10`, `git worktree list`, running agents.
2. **Reconcile**: merged PRs → close issues; failed CI → diagnose (read logs) before any re-run; stale `status:in-progress` without a branch/agent → back to `status:ready`.
3. **Select**: highest priority (p0 > p1 > p2, lower milestone first) issue whose dependencies are closed and not `status:blocked`/`status:needs-hardware`. Never finish an iteration with only status checks while executable issues exist.
4. **Execute**: yourself or ≤3–4 subagents in separate worktrees (`git worktree add ../nocturne-wt/<n> -b feature/<n>-slug`), disjoint files.
5. **Verify**: read the diff, run `ctest`, pluginval, renders yourself. Do not trust agent self-reports.
6. **Integrate**: PR with test evidence → independent-review agent → merge only with green CI.
7. **Update**: project/status.json, progress.md, blockers.md, issue comments with verification results, FEATURE_PARITY / PARAMETER_MATRIX implementation status.
8. **Reassess**: add issues (via project/backlog.json + `python3 scripts/sync_issues.py`, idempotent by Task ID) for gaps found.
9. **Continue/stop**: schedule the next iteration; back off on rate limits/CI waits; stop only when nothing executable remains (only owner blockers) and write the final report.

Forbidden: always-pass tests, loosening thresholds, inoperable GUI controls, claiming hardware fidelity without MEASURED data, copying manual text, merging red CI, bypassing branch protection, paid services without approval, duplicate issues, empty commits.
