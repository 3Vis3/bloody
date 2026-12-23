---
name: swarm
description: "Fan out N parallel workers, drain them, and return one report. Use for /swarm, 'swarm this', or parallel coverage, races, gauntlets, and exploration."
---

# Swarm

## Start

Open a checklist with one entry per phase before launching anything.

1. Frame
2. Fan out
3. Aggregate
4. Report

## Phase A: Frame

1. State the done predicate and the artifact or report the swarm must return.
2. Choose the shape. Partition into slices, race N workers on identical briefs, or mix both. For a race or mixed shape, declare `first pass`, `rank all`, or `best-of` before spawning.
3. Pick the delegation tool and worker models.
   - Use native subagents (`invoke_subagent` in Antigravity, `Agent` in Claude Code, `spawn_agent` in Codex) when workers stay on the parent provider, use a model it offers, and need no extra settings.
   - Use T3 Code `delegate_task` for cross-provider models, explicit model or reasoning options (`target.options`), isolated git worktrees (`isolation: "worktree"`), or background agents (`mode: "async"`). Call `orchestrator_capabilities` once per thread before the first `delegate_task` to confirm available providers, models, and options.
   - Omit model overrides to run workers on the parent model. For a model race, name each arm's provider, model, and options up front. If a requested provider or model is unavailable, stop and report it rather than substituting silently.
   - Do not invoke Antigravity's built-in shared-board `swarm` tool unless the user explicitly started a native `/swarm` session.
4. Isolate writes. Give each writing worker its own checkout or workspace (`isolation: "worktree"` in `delegate_task`, or `Workspace: "branch"` or `"share"` in `invoke_subagent`). Read-only exploration and verification workers can share the parent workspace (`isolation: "shared"` or `Workspace: "inherit"`). Never create a worker's worktree in the shell or inside its prompt.
5. Pin verification inputs. When workers verify or measure commits, each brief names the exact SHAs. A measurement brief also names the method: sample count, what one sample is, and order. The worker records both in its result.

## Phase B: Fan out

Spawn all N workers in parallel in one turn.

- With `delegate_task`: pass `mode: "async"`, `role`, `isolation`, and `target` when overriding provider, model, or options. Keep each returned `taskId`.
- With `invoke_subagent`: pass `TypeName` (`"self"` for full capabilities, `"research"` for read-only exploration), a distinct `Role`, `Workspace`, and `Prompt`.

Every brief stands alone because workers receive no parent conversation history. Include the goal, scope, exact slice or race arm, how to verify, and what to report. Reports use `PASS`, `ISSUES`, or `BLOCKED` with evidence. A worker that proves a defect reports `ISSUES` and lists every issue it can prove, not only the first.

After spawning, end your turn and wait for completion notifications. Do not poll running workers with `task_status`, `sleep`, or timers. Once woken, read completed results via `task_status` for `delegate_task` or the delivered subagent message. Cancel unneeded workers, such as losing arms in a `first pass` race, with `task_cancel` or `manage_subagents`.

If a worker drops out, proceed with N-1 and note it.

## Phase C: Aggregate

Read the terminal results. Drop a result that does not record the SHAs and method its brief names, and respawn that worker once as a new `delegate_task` or subagent. After a second miss, record a gap. A gap does not count as a pass.

For coverage, every required slice needs a result. For a race, apply the selection rule declared up front: `first pass`, `rank all`, or `best-of`. Do not paste raw worker dumps.

## Phase D: Report

Return one consolidated in-chat report with a result table, issue one-liners, gaps or dropouts, and the race rule when used.
