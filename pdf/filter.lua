-- Pandoc Lua filter for the book PDF.

-- Links to other chapters (*.md) become plain text: on the site they work,
-- in the PDF they would be broken external links.
function Link(el)
  local target = el.target
  if target:match("%.md$") or target:match("%.md#") then
    return el.content
  end
end

-- Unclassed code blocks get a class so that they are typeset by the same
-- (line-breaking) Highlighting environment as everything else.
function CodeBlock(el)
  if #el.classes == 0 then
    el.classes = { "text" }
  end
  if el.text:find("{{#", 1, true) then
    error("unexpanded mdBook directive in code block: " .. el.text:sub(1, 60))
  end
  return el
end

local function check(s)
  if s:find("{{#", 1, true) then
    error("unexpanded mdBook directive: " .. s:sub(1, 60))
  end
end

function Str(el) check(el.text) end
-- Inline code is typeset as \texttt with break opportunities after
-- / _ . - : , before a capital after a lowercase letter, and every 10
-- characters inside long unbroken tokens. Looks identical, but can wrap.
local special = {
  ["\\"] = "\\textbackslash{}", ["{"] = "\\{", ["}"] = "\\}",
  ["$"] = "\\$", ["&"] = "\\&", ["#"] = "\\#", ["^"] = "\\^{}",
  ["_"] = "\\_", ["%"] = "\\%", ["~"] = "\\textasciitilde{}",
  ["<"] = "\\textless{}", [">"] = "\\textgreater{}", ["|"] = "\\textbar{}",
  ["'"] = "\\textquotesingle{}", ["`"] = "\\textasciigrave{}",
  ['"'] = "\\textquotedbl{}", ["-"] = "{-}", [" "] = "\\ ",
}
local after = { ["/"] = true, ["_"] = true, ["."] = true, ["-"] = true,
                ["("] = true, [","] = true, ["="] = true, [":"] = true }

function Code(el)
  check(el.text)
  if #el.classes > 0 then return nil end
  local out, run, prev = {}, 0, ""
  for _, c in utf8.codes(el.text) do
    local ch = utf8.char(c)
    if prev:match("%l") and ch:match("%u") then
      out[#out + 1] = "\\allowbreak{}"; run = 0
    end
    out[#out + 1] = special[ch] or ch
    run = run + 1
    if after[ch] then
      out[#out + 1] = "\\allowbreak{}"; run = 0
    elseif run >= 10 and ch ~= " " then
      out[#out + 1] = "\\allowbreak{}"; run = 0
    end
    prev = ch
  end
  return pandoc.RawInline("latex", "\\texttt{" .. table.concat(out) .. "}")
end
function RawBlock(el) check(el.text) end
