// Entropy: a checkpoint of the home when a session starts, and the rules of this computer in what the model reads.
// It never stops opencode: whatever fails here is left out.
import { spawn } from "node:child_process"
import { readFileSync } from "node:fs"

export default {
  id: "entropyos",
  async setup(ctx) {
    let rules = ""
    try { rules = readFileSync("/usr/share/entropy/agents/AGENTS.md", "utf8") } catch {}
    const seen = new Set()
    const mark = (session) => {
      if (seen.has(session)) return
      seen.add(session)
      try {
        const child = spawn("/usr/lib/entropy/entropy-py", ["reverse", "mark", "--agent", "opencode", "--path", ctx.location.directory],
          { detached: true, stdio: "ignore" })
        child.on("error", () => {})
        child.unref()
      } catch {}
    }
    await ctx.session.hook("prompt", (event) => { mark(event?.sessionID ?? "") })
    await ctx.session.hook("context", (event) => { if (rules) event.system.push({ type: "text", text: rules }) })
  },
}
