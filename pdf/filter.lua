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
function Code(el) check(el.text) end
function RawBlock(el) check(el.text) end
