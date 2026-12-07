-- rex-annotate: annotate terminal output, then hand the notes to an agent.
--
--   require("annotate").setup()            -- defaults below
--   require("annotate").setup{
--     keys = { add = "alt+a", copy = false },  -- false leaves a key unbound
--     verdicts = { "yes", "no", "why?" },
--   }
--
-- Select text, copy it (Cmd+C, or turn on Copy on Selection), press the add
-- key, then answer yes / no or type a note. Repeat. The paste key sends every
-- pending annotation into the focused pane as one paste; the copy key puts
-- them on the clipboard. Either one clears the list.

local M = {}

M.defaults = {
  keys = {
    mode = "cmd+shift+m",       -- toggle annotate mode
    add = "cmd+shift+a",        -- annotate the copied text
    paste = "cmd+shift+enter",  -- paste all annotations into the focused pane
    copy = "cmd+shift+c",       -- copy all annotations to the clipboard
    review = "cmd+shift+r",     -- review / drop annotations
  },
  verdicts = { "yes", "no", "explain this to me", "not sure" },
}

-- ponytail: a JSON file, not Lua state, so notes survive `rex config reload`.
local DIR = os.getenv("XDG_STATE_HOME") or (os.getenv("HOME") .. "/.local/state")
local STATE = DIR .. "/rex-annotate.json"

local function load()
  local f = io.open(STATE)
  if not f then return {} end
  local items = rex.json.decode(f:read("*a")) or {}
  f:close()
  return items
end

local function save(items)
  rex.exec({ "mkdir", "-p", DIR })
  local f = assert(io.open(STATE, "w"))
  -- encode turns an empty table into {}, keep it an array
  f:write(#items == 0 and "[]" or rex.json.encode(items))
  f:close()
end

-- ponytail: clipboard runs where the Rex server runs, so this is local-server
-- only. A remote server would need the selection_copied event instead.
local READERS = { { "pbpaste" }, { "wl-paste", "-n" }, { "xclip", "-o", "-selection", "clipboard" } }
local WRITERS = { { "pbcopy" }, { "wl-copy" }, { "xclip", "-selection", "clipboard" } }

local function first_ok(cmds, opts)
  for _, argv in ipairs(cmds) do
    local r = rex.exec(argv, opts)
    if r and r.ok then return r end
  end
end

local function trim(s) return (s:gsub("^%s+", ""):gsub("%s+$", "")) end

-- Annotate mode: config actions can't hear events, so a `rex do` watcher runs
-- on this machine (where the actions and the list live), connected to the
-- server that holds the pane, local or remote. The side pane is a dumb display:
-- a raw `cat` the watcher writes into, so it runs on any host. Ctrl-C ends the
-- cat; the watcher sees it exit, copies the list, and stops.
local LABEL = "annotate"
-- Enter is the interrupt key and Ctrl-C the quit key: either ends cat.
-- Output keeps \n -> \r\n, so the watcher never sends a bare \r (= Enter).
local DISPLAY = { "/bin/sh", "-c", "stty raw -echo isig opost onlcr intr '^M' quit '^C'; exec cat" }
local WATCHER = [==[
-- started by the server there's no REX_BLOCK, so block calls name the session
local STATE, HINT, PANEL, SESSION, REX = %q, %q, %q, %q, %q
local T = "com.superlogical.terminal"
local last, current, shown
local function show(s)
  -- written as input: a \r would be Enter, which closes the pane
  return rex.block.call(T, "write", { session_id = SESSION, block_id = PANEL, data = (s:gsub("\r", "")) })
end
local function finish()
  rex.exec({ REX, "do", "annotate_copy" })
  rex.stop(0)
end
local function render(force)
  local f = io.open(STATE)
  local raw = f and f:read("*a") or "[]"
  if f then f:close() end
  if raw == last and not force then return end
  last = raw
  local items = rex.json.decode(raw) or {}
  local out = { "\27[2J\27[H\27[1;30;43m ● ANNOTATE MODE \27[0m\n",
    "\27[2mselect text anywhere to annotate\n" .. HINT .. "\27[0m\n\n",
    #items .. " pending\n\n" }
  if current then -- the selection the prompt is asking about, in full
    out[#out + 1] = "\27[1;33mnow annotating:\27[0m\n> " .. current:gsub("\n", "\n> ") .. "\n\n"
  end
  for i, it in ipairs(items) do
    local quote = it.quote:gsub("\n", "\n   > ")
    out[#out + 1] = ("%%d. \27[2m> %%s\27[0m\n   \27[1m%%s\27[0m\n\n"):format(i, quote, it.note)
  end
  local ok, err = show(table.concat(out))
  if not ok then
    if not shown then error("annotate: can't draw the pane: " .. tostring(err)) end
    finish() -- the pane is gone
  end
  shown = true
end
rex.session.attach{ session_id = SESSION }
rex.sleep(0.5) -- let the display set its terminal to raw first
render(true)
rex.every(0.5, render) -- ponytail: poll the file; paste/copy/review change it too
rex.on("terminal.child_exited", function(ctx)
  if ctx.block_id == PANEL then finish() end
end)
-- Rex's own mouse selection sends selection_copied. TUIs that handle the
-- mouse themselves (Claude Code, vim, …) copy with OSC 52: clipboard_written.
local prev, prev_at = nil, 0
local function on_copy(method)
  return function(ctx, ev)
    if ctx.block_id == PANEL then return end
    local text = ev.text
    if not text and ev.id then -- large copies come in two steps
      local r = rex.block.call(T, method, { session_id = ctx.session_id, block_id = ctx.block_id, id = ev.id, max_bytes = 983040 })
      text = r and r.data
    end
    if not (text and text:match("%%S")) then return end
    -- some programs copy the same text twice in a row
    if text == prev and os.time() - prev_at <= 1 then return end
    prev, prev_at = text, os.time()
    current = text
    render(true)
    rex.exec({ REX, "do", "annotate_add", "quote=" .. text }) -- runs on this machine
    current = nil
    render(true)
  end
end
rex.on("terminal.selection_copied", on_copy("blob_read"))
rex.on("terminal.clipboard_written", on_copy("clipboard_read"))
]==]

-- The server's PATH is minimal on macOS, so also try the app's own copy.
local function rex_bin(override)
  for _, bin in ipairs({ override or "rex",
    os.getenv("HOME") .. "/Library/Application Support/com.superlogical.rex/RexServer/Versions/Current/Rex Server.app/Contents/MacOS/rex" }) do
    local r = rex.exec({ bin, "version" })
    if r and r.ok then return bin end
  end
  error("annotate: can't find the rex binary, set setup{ rex = \"/path/to/rex\" }")
end

local function find_panel()
  local r = rex.session.list_blocks{}
  for _, b in ipairs(r and r.blocks or {}) do
    if b.label == LABEL then return b.block_id end
  end
end

-- One annotation per block: the quoted text, then the verdict.
function M.format(items)
  local out = {}
  for i, it in ipairs(items) do
    out[#out + 1] = ("%d. > %s\n   %s"):format(i, it.quote:gsub("\n", "\n   > "), it.note)
  end
  return "Annotations on the output above:\n\n" .. table.concat(out, "\n\n") .. "\n"
end

-- palette rows are one line: fold whitespace, let the palette clip
local function short(s) return (s:gsub("%s+", " ")) end
local function preview(s) s = short(s) return #s > 40 and s:sub(1, 39) .. "…" or s end

function M.setup(opts)
  opts = opts or {}
  local keys = {}
  for name, key in pairs(M.defaults.keys) do
    keys[name] = key
    if opts.keys and opts.keys[name] ~= nil then keys[name] = opts.keys[name] end
  end
  local verdicts = opts.verdicts or M.defaults.verdicts
  -- Ask for a note on one quote. nil means the person cancelled.
  local function ask(quote)
    local picked = rex.ui.pick{
      -- the title sits in the field, so keep it short; the quote is in
      -- the placeholder (gone once you type) and in full in the pane
      title = "Annotate",
      placeholder = "“" .. preview(quote) .. "” — pick or type a note",
      items = verdicts,
      allow_other = true,
    }
    if picked == nil then return nil end
    return type(picked) == "table" and picked.text or picked
  end

  local function add(quote, note)
    local items = load()
    items[#items + 1] = { quote = quote, note = note }
    save(items)
    return #items
  end

  rex.action{
    name = "annotate_add",
    title = "Annotate: Add Note to Copied Text",
    category = "Annotate",
    args = { quote = "string?", note = "string?" },
    run = function(ctx, args)
      local quote = args.quote
      if not quote then
        local r = first_ok(READERS)
        quote = r and r.stdout or ""
      end
      quote = trim(quote)
      if quote == "" then
        rex.log("warn", "annotate: clipboard is empty, copy a selection first")
        return
      end

      local note = args.note or ask(quote)
      if note == nil then return end
      return { count = add(quote, note) }
    end,
  }

  rex.action{
    name = "annotate_paste",
    title = "Annotate: Paste Notes into Pane",
    category = "Annotate",
    run = function(ctx)
      local items = load()
      if #items == 0 then return end
      local _, err = rex.call("block.event", {
        session_id = ctx.session_id,
        block_id = ctx.block_id,
        event = { type = "paste", payload = { text = M.format(items) } },
      })
      if err then error(err) end
      save({})
      return { count = #items }
    end,
  }

  rex.action{
    name = "annotate_copy",
    title = "Annotate: Copy Notes",
    category = "Annotate",
    run = function()
      local items = load()
      if #items == 0 then return end
      if not first_ok(WRITERS, { stdin = M.format(items) }) then
        error("annotate: no clipboard tool found")
      end
      save({})
      return { count = #items }
    end,
  }

  rex.action{
    name = "annotate_review",
    title = "Annotate: Review / Remove Notes",
    category = "Annotate",
    run = function()
      local items = load()
      if #items == 0 then return end
      local list = {}
      for i, it in ipairs(items) do
        list[i] = { id = tostring(i), title = short(it.note), subtitle = short(it.quote), selected = true }
      end
      local keep = rex.ui.pick{ title = "Keep these annotations", items = list, multiple = true, confirm = "Keep" }
      if keep == nil then return end
      local kept = {}
      for _, id in ipairs(keep) do kept[#kept + 1] = items[tonumber(id)] end
      save(kept)
      return { count = #kept }
    end,
  }

  rex.action{
    name = "annotate_mode",
    title = "Annotate: Toggle Annotate Mode",
    description = "While on, every mouse selection asks for a note.",
    category = "Annotate",
    run = function(ctx)
      local panel = find_panel()
      if panel then
        -- Ctrl-C ends the script, and the pane closes with it.
        rex.block.call("com.superlogical.terminal", "write", { block_id = panel, data = "\3" })
        return { mode = "off" }
      end
      local hint = {}
      for _, k in ipairs({ { "paste", "paste" }, { "review", "review" }, { "mode", "stop" } }) do
        if keys[k[1]] then hint[#hint + 1] = keys[k[1]] .. " " .. k[2] end
      end
      hint[#hint + 1] = "enter copy & stop"
      hint = table.concat(hint, " · ")
      local split, err = rex.session.new_split{
        anchor_id = ctx.block_id,
        direction = "horizontal",
        side = "after",
        ratio = 0.72,
        layout = { block = {
          flavor = "com.superlogical.terminal.shell",
          label = LABEL,
          options = { shell = "none", command = DISPLAY },
        } },
      }
      if err then error(err) end
      local bin = rex_bin(opts.rex)
      local argv = { bin }
      if ctx.server then argv[#argv + 1] = "-S"; argv[#argv + 1] = ctx.server end
      for _, a in ipairs({ "do", "--all", "-e", WATCHER:format(STATE, hint, split.block_ids[1], ctx.session_id, bin) }) do
        argv[#argv + 1] = a
      end
      assert(rex.exec.start(argv, { detach = true }))
      return { mode = "on", server = ctx.server }
    end,
  }

  for name, key in pairs(keys) do
    if key then rex.bind(key, "annotate_" .. name) end
  end
end

return M
