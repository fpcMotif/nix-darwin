-- Rex configuration (~/.config/rex/init.lua)
-- Matches Ghostty keybindings and search plane chords while adding Rex power features.

-- ── Splits — create ──
rex.bind("cmd+d", "pane.split", { direction = "right" })
rex.bind("shift+cmd+d", "pane.split", { direction = "down" })
rex.bind("shift+cmd+f", "pane.zoom")
rex.bind("ctrl+cmd+f", "client.window.fullscreen.toggle")

-- ── Splits — navigate (cmd+alt+arrow matches Ghostty / avoids Neovim conflicts) ──
rex.bind("alt+cmd+left", "pane.focus", { direction = "left" })
rex.bind("alt+cmd+right", "pane.focus", { direction = "right" })
rex.bind("alt+cmd+up", "pane.focus", { direction = "up" })
rex.bind("alt+cmd+down", "pane.focus", { direction = "down" })

-- ── Splits — resize directly ──
rex.bind("ctrl+cmd+left", "pane.resize", { direction = "left", amount = 10 })
rex.bind("ctrl+cmd+right", "pane.resize", { direction = "right", amount = 10 })
rex.bind("ctrl+cmd+up", "pane.resize", { direction = "up", amount = 10 })
rex.bind("ctrl+cmd+down", "pane.resize", { direction = "down", amount = 10 })

-- ── Splits — equalize / balance ──
rex.bind("shift+cmd+0", "pane.balance")

-- ── Tabs ──
rex.bind("shift+cmd+left", "client.tab.previous")
rex.bind("shift+cmd+right", "client.tab.next")

-- ── Posh Key Mode: Dedicated Resize Mode ──
-- Press cmd+r to enter resize mode; arrows resize smoothly, shift+arrows resize coarsely, Esc/Enter leaves.
rex.bind("cmd+r", "client.mode.enter", { name = "resize" })
rex.bind("resize/left", "pane.resize", { direction = "left", amount = 5 })
rex.bind("resize/right", "pane.resize", { direction = "right", amount = 5 })
rex.bind("resize/up", "pane.resize", { direction = "up", amount = 5 })
rex.bind("resize/down", "pane.resize", { direction = "down", amount = 5 })
rex.bind("resize/shift+left", "pane.resize", { direction = "left", amount = 15 })
rex.bind("resize/shift+right", "pane.resize", { direction = "right", amount = 15 })
rex.bind("resize/shift+up", "pane.resize", { direction = "up", amount = 15 })
rex.bind("resize/shift+down", "pane.resize", { direction = "down", amount = 15 })
rex.bind("resize/escape", "client.mode.exit")
rex.bind("resize/enter", "client.mode.exit")

-- ── Zsh Search Plane Chords (^G Plane) ──
-- Types prompt search plane chords matching Ghostty's text:\x07... bindings
local function send_terminal_data(data)
  return function(ctx)
    rex.block.call("com.superlogical.terminal", "write", {
      session_id = ctx.session_id,
      block_id = ctx.block_id,
      data = data,
    })
  end
end

rex.action{
  name = "search_content",
  title = "Search File Contents (Ripgrep)",
  description = "Trigger zsh ^G f chord for interactive ripgrep",
  run = send_terminal_data("\a" .. "f"),
}

rex.action{
  name = "search_dir",
  title = "Jump to Directory (Zoxide)",
  description = "Trigger zsh ^G d chord for interactive directory jump",
  run = send_terminal_data("\a" .. "d"),
}

rex.action{
  name = "search_kill",
  title = "Kill Process",
  description = "Trigger zsh ^G k chord for interactive process killer",
  run = send_terminal_data("\a" .. "k"),
}

rex.action{
  name = "search_git_branch",
  title = "Switch Git Branch",
  description = "Trigger zsh ^G ^B chord for git branch picker",
  run = send_terminal_data("\a" .. "\002"),
}

rex.bind("cmd+f", "search_content")
rex.bind("cmd+j", "search_dir")
rex.bind("shift+cmd+k", "search_kill")
rex.bind("cmd+b", "search_git_branch")

-- ── Agents: Claude Code, Antigravity (agy), Plannotator ──
local function pane_cwd(ctx)
  local target = { session_id = ctx.session_id, block_id = ctx.block_id }
  local reported = rex.block.call("com.superlogical.terminal", "pwd", target)
  local dir = reported and (reported.pwd or reported.path or reported.cwd)
  if type(dir) == "string" and dir ~= "" then
    dir = dir:gsub("^file://[^/]*", "")
    return (dir:gsub("%%(%x%x)", function(hex) return string.char(tonumber(hex, 16)) end))
  end
  local proc = rex.block.call("com.superlogical.terminal", "process", target)
  local running = proc and (proc.foreground or proc.child)
  return (running and running.cwd) or os.getenv("HOME")
end

local function program(ctx, argv)
  return { block = {
    flavor = "com.superlogical.terminal.shell",
    label = argv[1],
    options = { command = argv, interactive = true, cwd = pane_cwd(ctx) },
  } }
end

local function in_split(argv)
  return function(ctx)
    local _, err = rex.session.new_split{
      anchor_id = ctx.block_id,
      direction = "horizontal",
      side = "after",
      focus = true,
      layout = program(ctx, argv),
    }
    if err then error(err) end
  end
end

local function in_tab(argv)
  return function(ctx)
    local _, err = rex.session.new_window{ layout = program(ctx, argv) }
    if err then error(err) end
  end
end

local agent_actions = {
  { "claude_split", "Claude Code: Split", in_split({ "claude" }), "alt+cmd+c" },
  { "claude_tab", "Claude Code: New Tab", in_tab({ "claude" }), "alt+shift+cmd+c" },
  { "claude_plan", "Claude Code: Plan Mode Split (Plannotator review)", in_split({ "claude", "--permission-mode", "plan" }), "alt+cmd+p" },
  { "agy_split", "Antigravity: Split", in_split({ "agy" }), "alt+cmd+g" },
  { "agy_tab", "Antigravity: New Tab", in_tab({ "agy" }), "alt+shift+cmd+g" },
  { "agy_plan", "Antigravity: Plan Mode Split", in_split({ "agy", "--mode", "plan" }), "alt+shift+cmd+p" },
  { "plannotator_review", "Plannotator: Review Diff", in_split({ "plannotator", "review" }), "alt+cmd+r" },
  { "plannotator_inbox", "Plannotator: Inbox", in_tab({ "plannotator", "inbox" }), "alt+cmd+i" },
}

for _, a in ipairs(agent_actions) do
  rex.action{ name = a[1], title = a[2], category = "Agents", run = a[3] }
  rex.bind(a[4], a[1])
end

-- ── rex-annotate ──
require("annotate").setup()

local xdg_config = os.getenv("XDG_CONFIG_HOME")
local rex_config_dir = ((xdg_config and xdg_config ~= "") and xdg_config or (os.getenv("HOME") .. "/.config")) .. "/rex"

local function load_if_exists(path, after)
  local f = io.open(path, "r")
  if not f then return end
  f:close()
  dofile(path)
  if after then after() end
end

local codiff_file = io.open(rex_config_dir .. "/codiff.lua", "r")
if codiff_file then
  codiff_file:close()
  require("codiff")
end

-- ── rex-github: PR and issue panel (https://github.com/luongnv89/rex-extensions/tree/main/github) ──
load_if_exists(rex_config_dir .. "/rex-extensions/github/rex-github.lua", function()
  rex.bind("cmd+shift+g", "github_panel")
end)

-- ── rex-agents-hud: agent switcher & floating HUD (https://github.com/justinyanme/rex-agents-hud) ──
load_if_exists(rex_config_dir .. "/rex-agents-hud/init.lua")

rex.set("resume.trust.agy", {
  command = { "agy", { "--resume", "--conversation", "-r" }, rex.match.uuid },
  flags = {
    ["--model"] = { "keep", values = 1 },
    ["--effort"] = { "keep", values = 1 },
    ["--mode"] = { "keep", values = 1 },
    ["--add-dir"] = { "keep", values = 1 },
    ["--project"] = { "keep", values = 1 },
    ["--agent"] = { "keep", values = 1 },
    ["--settings"] = { "keep", values = 1 },
    ["--dangerously-skip-permissions"] = "keep",
    ["--sandbox"] = "keep",
    ["--remote-control"] = "keep",
    ["--remote-agent"] = "keep",
    ["--no-server"] = "keep",
    ["--continue"] = "drop",
    ["-c"] = "drop",
  },
  except = { "acp", "agent", "agents", "agentview", "changelog" },
})

rex.set("resume.trust.ssh", {
  command = { "ssh", rex.match.any },
  flags = {
    ["-A"] = "keep",
    ["-p"] = { "keep", values = 1 },
    ["-i"] = { "keep", values = 1 },
    ["-J"] = { "keep", values = 1 },
  },
  detect = true,
})

local function shell_quote(s)
  return "'" .. tostring(s):gsub("'", "'\\''") .. "'"
end

local quick_agents = {
  { id = "agy", title = "Antigravity (agy)", subtitle = "Start agy in split", argv = { "agy" } },
  { id = "agy_plan", title = "Antigravity (plan)", subtitle = "Start agy --mode plan in split", argv = { "agy", "--mode", "plan" } },
  { id = "claude", title = "Claude Code", subtitle = "Start claude in split", argv = { "claude" } },
  { id = "codex", title = "Codex CLI", subtitle = "Start codex in split", argv = { "codex" } },
  { id = "pi", title = "Pi", subtitle = "Start pi in split", argv = { "pi" } },
  { id = "plannotator_review", title = "Plannotator Review", subtitle = "Start plannotator review in split", argv = { "plannotator", "review" } },
}

rex.action{
  name = "quick_agent_launch",
  title = "Agents: Quick Launch in Split…",
  category = "Agents",
  run = function(ctx)
    local items = {}
    local by_id = {}
    for _, item in ipairs(quick_agents) do
      items[#items + 1] = { id = item.id, title = item.title, subtitle = item.subtitle }
      by_id[item.id] = item.argv
    end
    local choice = rex.ui.pick{
      title = "Launch agent",
      placeholder = "Filter agents",
      items = items,
    }
    if choice == nil then return end
    local id = type(choice) == "table" and choice.id or choice
    local argv = by_id[id]
    if not argv then return end
    in_split(argv)(ctx)
  end,
}
rex.bind("alt+cmd+l", "quick_agent_launch")

rex.action{
  name = "quick_new_branch",
  title = "VCS: New Branch or JJ Change…",
  category = "VCS",
  run = function(ctx)
    local name = rex.ui.input{
      title = "New branch or jj change",
      placeholder = "feature/...",
      confirm = "Create",
    }
    if name == nil then return end
    name = name:gsub("^%s+", ""):gsub("%s+$", "")
    if name == "" then return end
    local cwd = pane_cwd(ctx)
    local is_jj = rex.exec({ "test", "-d", cwd .. "/.jj" })
    local cmd
    if is_jj and is_jj.ok then
      cmd = "jj new -m " .. shell_quote(name) .. "\r"
    else
      cmd = "git switch -c " .. shell_quote(name) .. "\r"
    end
    rex.block.call("com.superlogical.terminal", "write", {
      session_id = ctx.session_id,
      block_id = ctx.block_id,
      data = cmd,
    })
  end,
}
rex.bind("alt+cmd+b", "quick_new_branch")

local home = os.getenv("HOME") or ""
local ws_lua_dir = home .. "/.local/share/rex-workspaces/lua"
local ws_init = io.open(ws_lua_dir .. "/rex-workspaces/init.lua", "r")
if ws_init then
  ws_init:close()
  package.path = ws_lua_dir .. "/?.lua;" .. ws_lua_dir .. "/?/init.lua;" .. package.path
  local ws = require("rex-workspaces")
  ws.setup({
    repos = "find ~/devv -maxdepth 2 -name .git -exec dirname {} \\; 2>/dev/null; echo ~/nix-config",
    layout = function(wt)
      return rex.layout.horizontal(0.6, ws.pane(wt, "agy"), ws.pane(wt))
    end,
  })
  rex.bind("alt+cmd+o", "workspaces_open_repo")
  rex.bind("alt+cmd+w", "workspaces_open")
  rex.bind("alt+shift+cmd+w", "workspaces_finish")
end

load_if_exists(rex_config_dir .. "/rex_durable.lua")

local collab_root = home .. "/.agents/skills/rex-collab"
local collab_board = io.open(collab_root .. "/integrations/board.lua", "r")
if collab_board then
  collab_board:close()
  dofile(collab_root .. "/integrations/board.lua")(collab_root)
end

load_if_exists(rex_config_dir .. "/rephrase.lua")
