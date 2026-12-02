/**
 * ff4-todo-sync — mirror docs/todos.json into the rpiv-todo list.
 *
 * The rpiv-todo extension keeps its tasks in an in-memory store that only the
 * `todo` tool writes; a session-state entry alone is not enough for /todos to
 * show anything.  This extension runs at session start (and on /todosync) and:
 *
 *   1. reads the project backlog (docs/todos.json, found from the cwd);
 *   2. if the todo list is empty, creates every backlog item through the real
 *      todo tool (ctx.executeTool), so /todos and the todo-loop see them;
 *   3. otherwise updates the status of the matching tasks (pending /
 *      in_progress / completed) by metadata.todo_id.
 *
 * It never invents work: the list is the project's docs/todos.json.
 */
import { readFileSync, existsSync } from "node:fs";
import { join, dirname } from "node:path";

const MAP_OUT: Record<string, string> = {
  done: "completed",
  doing: "in_progress",
  open: "pending",
  ready: "pending",
  blocked: "pending",
};

function findBacklog(start: string): string | null {
  let dir = start;
  for (let i = 0; i < 8; i++) {
    const p = join(dir, "docs", "todos.json");
    if (existsSync(p)) return p;
    const up = dirname(dir);
    if (up === dir) break;
    dir = up;
  }
  return null;
}

export default function (pi: any) {
  let syncedThisSession = false;

  async function sync(ctx: any, force = false) {
    const path = findBacklog(ctx.cwd ?? process.cwd());
    if (!path) return { ok: false, reason: "no docs/todos.json" };
    let todos: any[] = [];
    try {
      todos = JSON.parse(readFileSync(path, "utf8")).todos ?? [];
    } catch (e) {
      return { ok: false, reason: "bad JSON" };
    }
    if (!todos.length) return { ok: false, reason: "empty backlog" };

    const listed = await ctx.executeTool("todo", { action: "list" });
    const existing = listed?.details?.tasks ?? listed?.structuredContent?.tasks ?? [];
    const byTodoId = new Map<string, any>();
    for (const t of existing) {
      const id = t?.metadata?.todo_id;
      if (id) byTodoId.set(String(id), t);
    }

    if (existing.length === 0) {
      const tasks = todos.map((t: any) => ({
        subject: `[${t.id}] ${t.title}`,
        description: [t.notes, t.guard ? `guard: ${t.guard}` : ""]
          .filter(Boolean)
          .join("\n"),
        activeForm: t.title,
        metadata: {
          todo_id: t.id,
          priority: t.priority ?? 5,
          type: t.type ?? "feature",
          depends: t.depends ?? [],
          guard: t.guard ?? "",
        },
      }));
      const created = await ctx.executeTool("todo", { action: "create", tasks });
      const made = created?.details?.tasks ?? created?.structuredContent?.tasks ?? [];
      for (const t of made) {
        const id = t?.metadata?.todo_id;
        if (!id) continue;
        const want = todos.find((x: any) => x.id === id);
        const status = want ? MAP_OUT[want.state] ?? "pending" : "pending";
        if (status !== "pending") {
          await ctx.executeTool("todo", { action: "update", id: t.id, status });
        }
      }
      return { ok: true, created: made.length };
    }

    let updated = 0;
    for (const t of existing) {
      const id = t?.metadata?.todo_id;
      if (!id) continue;
      const want = todos.find((x: any) => x.id === id);
      if (!want) continue;
      const status = MAP_OUT[want.state] ?? "pending";
      if (t.status !== status) {
        await ctx.executeTool("todo", { action: "update", id: t.id, status });
        updated++;
      }
    }
    return { ok: true, updated };
  }

  async function hydrate(ctx: any) {
    if (syncedThisSession) return;
    syncedThisSession = true;
    try {
      const r = await sync(ctx);
      if (r?.ok && ctx.hasUI)
        ctx.ui.notify(
          `ff4 backlog synced: ${r.created ?? 0} created, ${r.updated ?? 0} updated`,
          "info",
        );
    } catch (e) {
      /* never break a session for the backlog */
    }
  }

  // session_start covers a fresh session; agent_start/before_agent_start make
  // /reload or any later turn hydrate a session that was already running when
  // the extension was installed (the case that left /todos empty).
  pi.on("session_start", async (_e: any, ctx: any) => hydrate(ctx));
  pi.on("agent_start", async (_e: any, ctx: any) => hydrate(ctx));
  if (typeof pi.on === "function")
    pi.on("before_agent_start", async (_e: any, ctx: any) => hydrate(ctx));

  pi.registerCommand("todosync", {
    description: "Mirror docs/todos.json into the todo list",
    handler: async (_args: string, ctx: any) => {
      const r = await sync(ctx, true);
      ctx.ui.notify(
        r?.ok
          ? `ff4 backlog: ${r.created ?? 0} created, ${r.updated ?? 0} updated`
          : `ff4 backlog not synced: ${r?.reason ?? "unknown"}`,
        r?.ok ? "info" : "warn",
      );
    },
  });
}
