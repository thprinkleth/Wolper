# Overlay menu design

Apply these rules to all shared and product menu UI, product tool windows, and
every panel drawn over the game. Build from the `OverlayMenuTheme` tokens and
the `UiWidgets` controls instead of raw `IM_COL32` values or hand-drawn
controls.

## Structure

- The menu is a toolbar, a page that uses the full window width, and a dock
  floating over the bottom of the page. The dock shows every product page as
  a coloured icon, then Keybinds and Appearance after a divider. Icons near
  the pointer grow, the one under it shows its name, and a dot marks the
  chosen page. Product icons can be dragged into a new order, which is
  saved with the interface settings; Keybinds and Appearance keep their
  places at the end. The page keeps `Metrics::PageBottomSpacing` free at its end so
  it can scroll clear of the dock. A wide page that scrolls as a whole in its
  own area runs on under the dock the same way and fades out just above it; a
  card that scrolls a list inside it stops that far above the bottom.
- A product tab that lays out in columns returns `ProductExtension::WidePage`
  from its `renderTab`. The menu then glides to a window of the screen's shape
  (1600 by 900, or the size the player gave it) while that tab shows, and back
  when it is left, and the zoom button fills the screen. Such a page has one row
  of views under no `PageHeader`, fits above the dock without the page
  scrolling, and lets only a long list scroll inside its own card. Use it for
  pages of many figures read side by side, not for settings. A page of
  settings can return it for a single view of that kind and keeps its
  `PageHeader` then.
- The menu shows that it can be resized: a zoom button beside the close
  button glides it to the screen's height and back (double-clicking the
  empty toolbar does the same), and the bottom-right corner carries a
  visible grip. Every edge resizes as well.
- The toolbar carries a search button (Ctrl+F) that finds a setting on any
  page by words of its label, its section, its page or view, and its help,
  forgiving one mistyped letter. It opens as the field alone. A result shows
  its page's dock icon, its label, and under it the way to it as steps with
  an arrow head between them (page, view, section). At its right a result
  carries its row's own control (switch, slider, choices, key), so the
  setting changes there; a control wider than about three fifths of the
  result is left to its page. Choosing a result opens its page and view,
  scrolls to the row and lights it for a moment. The keys work the chosen
  result's control: Space flips a switch, and the left and right arrows set
  a switch off and on, move to the next choice, or move a slider a fiftieth
  of its range. A key goes to the control, and not into the field, once the
  typing has paused for 0.4 seconds or the result was chosen with the up
  and down arrows or the pointer; a bar then marks the result. A key struck
  in the flow of typing is text, and so is a space the chosen result's own
  label goes on with ("death" before "Death recap") unless the result is
  marked. Rows and `PageHeader` views
  are found by themselves: while the search is open each page is drawn once
  a view out of sight for its rows to be read. A page that switches views
  without `PageHeader` names them with `SearchViews`, and one whose views
  are not settings can leave them out while `ReadingForSearch` is true.
- A result's control is the page's: the page is drawn inside a window the
  size of the control and scrolled to it, once a frame for each result, so
  what the page does on a change happens. `ReadingForSearch` is true then
  as well, section and card grounds are left out, and the page is laid out
  very tall. A row drawn with `UiWidgets` rows or `BeginRow` needs nothing
  for it; keep what a page does while `ReadingForSearch` is true cheap.
- A page opens with `PageHeader`: a large bold title, one sentence about the
  page, and on the right either the product's master switch or a segmented
  choice between the page's views. Once the title scrolls away, its name
  settles into the toolbar. On a page with views, the chosen view stands
  beside the name on a lighter surface of its own with a chevron, and a click
  opens a menu of the views; a view chosen there keeps the page scrolled just
  below its header, so the menu stays in reach.
- Settings live in sections (`BeginSection` / `EndSection`): rounded lists of
  rows separated by hairlines. A section title is the first line inside the
  list, in sentence case, with an optional "?" for a note about the whole
  list; nothing that belongs to a list or card sits loose above it. A footer
  below the list is only for a note every player must see.
- A row is a label, an optional "?" after it, and one control on the right
  (`SwitchRow`, `SliderRow`, `SegmentedRow`, `KeybindRow`, `ColorRow`,
  `ButtonRow`, `ValueRow`, `ActionRow`, or `BeginRow` / `EndRow` for a custom
  control). The row's help text shows behind the "?" on hover. Leave it out
  when the label says enough. Text under a label is for data, such as an
  account name or a status detail, not for explanations.
- Sliders, segmented controls, and keys share one control column per list
  width, so they start and end at the same place in every row and every list
  of that width, indented or not. Switches, buttons, and colour wells keep
  their own size at the right edge. A control wider than half the list goes
  under its label, and then every slider, segmented control, and key in every
  list of that width goes under its label too, so the lists keep one layout.
  Settings in narrow columns, such as under a drawing of what they do, have
  `StackedRows` around them: each control under its label, as wide as the column.
- A switch row toggles from anywhere on the row. Actions that belong to a
  list, such as Add profile or Sign out, are `ActionRow`s in that list.
- An action on a list row that can't be undone, such as deleting a saved
  match, is a `HoldButton` rather than a second button asking to confirm: held
  for half a second it fills with the danger colour from its foot and acts, and
  let go early it empties again.
- A product that keeps files or lists of the player's own ends its settings
  with `SavedData::Section`: a row for each kind, with how many there are and
  their size, and a Delete for all of it. Delete is a `HoldButton` held for a
  second, and its tooltip names what goes, how much and what goes with it.
  Kinds that a player may want to keep apart, such as recordings and stats,
  are rows of their own. What the game or Wolper itself needs to work is left
  out. A page that shows those sizes anyway has the Delete beside them instead.
- Free-form content inside a list (a picker, a preview, a set of tiles) goes
  in `BeginBlock` / `EndBlock`. Content that is not a list goes in a card
  (`BeginCard`) under a `SectionHeader`.
- A wide view of figures can stand on the page without cards: its parts in
  columns, each under its name, with the room between them doing the
  separating, not lines. `PageRoom` says how tall it can be and a `Region`
  lays a part out in its column. Settings on such a view keep their list and
  their usual rows. Several tables stand side by side so all of them are seen
  without scrolling: each with the columns and as many of its first rows as
  the window has room for. A "Show all" button under one shows its other rows
  in place, "Show fewer" takes them back, and the page scrolls as a whole. No
  table scrolls in itself. A figure whose column has no room is told while its
  row is pointed at. What a figure is made of can stand beside it as a bar in
  the parts' colours, with their icons, names and shares on hover.
- Dependent options sit indented under the option they depend on, inside the
  same list: `BeginReveal` when they only exist while it is on, or an indent
  of `Metrics::RevealIndent` (with `BeginDisabled` when they should stay
  visible but greyed out). A status line's text starts at the same indent, so
  actions on what it describes, such as Sign out, line up under it.
- Recording a key opens a sheet in the middle of the screen over a dimmed
  backdrop. It names the action, shows the key being replaced, and offers
  Cancel and, for feature keys, Remove key; Escape cancels. A key pressed with
  Ctrl, Alt or Shift held becomes a combination, and one of those let go alone
  is the key itself. An action on F still works while Shift is held, unless
  another action uses Shift+F. What Windows keeps for itself, such as Alt+Tab,
  can't be recorded.
- Keybinds draws the player's keyboard and mouse with every key any product
  uses, in the layout Windows has for the game, with F13 to F24 as a thin row
  over the F keys. A key has the colour of the product that uses it, and one that
  several use is a stack with a key in each of their colours. Pointing at it
  lists each action with its product's icon. A "!" marks two actions that get in
  each other's way. A key that only does something with Ctrl, Alt or Shift is
  faint; holding or clicking one of those shows its combinations. Pointing at a
  key or a row lights what belongs together, and a click goes to the rows. A
  click on a product shows its keys and its rows alone until another is chosen.
  The lists stand beside the keyboard, which stays in view while they scroll,
  and under it only where the menu is too narrow. Beside the lists the number
  pad and the mouse go under the keyboard, so its keys can be larger, unless the
  menu is too low for that.
- Every shortcut of a product is a `KeybindRow` in `renderKeybinds`, so the
  player can change it; a page never tests for a fixed key. What everyone
  expects is not listed and stays as it is: the mouse and its wheel, Escape,
  Enter, the arrows in a list, Ctrl+V in a text field. The label is the action
  in plain words, with help where a newcomer could not guess it. The
  `HotkeyKind` says where the key works: `Page` for one that only works on a
  page or in an editor. Section titles name that place ("Replay camera"),
  since the search and the keyboard show them without the product. Tooltips and
  hints that name a key take it from the binding, with `InputBinding::WithKey`.
- Bindings are read with `InputBinding::IsDown`, or `InputBinding::Press` for
  the moment one is pressed. An array of them has `InputBinding::BindingCount`
  places, looked up with `InputBinding::Index`.
- A product can ask how a new player wants it set up the first time its page
  shows, with `SetupSheet` after the page is drawn: a few rows of
  `ChoiceCard`s over the menu, blurred behind it, that apply as they are
  picked, and one Done. Only what the player had before stays a choice next
  to the presets, so nothing they set up is lost; it saves that the sheet was
  answered and never opens again.
- Pages with many sections use `BeginColumns` so wide windows show two
  columns and narrow ones stack them. The page keeps a readable width on very
  wide windows. A surface that belongs to the whole page, such as the
  crosshair's canvas, stays in view beside the settings while the page
  scrolls instead of the settings scrolling in a box of their own.
- A page with keys or mouse actions of its own shows each where it acts, not
  in a tooltip: a keycap at the end of the action's row, and the mouse's
  buttons under the surface they work on, lit while held. The page takes its
  keys from the window's messages (`handleWndProc`) while it has the keyboard,
  so the game does not act on them too, and leaves letters alone: they are the
  game's abilities.
- Every scrolling area ends with `ScrollAffordance`: fades where content
  continues past the edge, and a slim, draggable bar on its right edge that
  only shows while the content moves or the pointer is there. A list on a
  see-through panel over the game ends with `RowScrollAffordance`, which fades
  the rows themselves.

## Look

- Surfaces are untinted greys that get lighter as they come forward: the
  near-black page, lists and cards, controls inside lists, then the dock,
  pop-ups, tooltips, and sheets. Lists, cards, pop-ups, the dock, and the
  window carry a faint light rim (`Palette::Rim`) that lifts them off the
  dark behind them; the menu, the dock, and sheets also float on a soft
  shadow (`DrawShadow`). Do not put lists inside lists or cards inside
  cards.
- Accent is for selection, focus rings, switches that are on, slider fills,
  and the one primary action on a page. Chosen segments are a neutral
  lighter fill. Text on an accent fill uses `Palette::OnAccent`.
- Tones (`Success`, `Warning`, `Danger`, `Info`) mark state through a status
  dot, a notice icon, or warning text. Do not add side stripes, thick
  coloured borders, gradients, glows, or halos.
- Things that differ in kind and not in state, such as the parts of a total,
  take their colours from `Palette::Hue`, flat and the same for the same kind
  everywhere. Where one of a few such kinds is picked from a list, each row
  can start with a bar of its colour, faint on the ones not picked.
- What a total is made of is a ring (`DrawRingShares`), clockwise from the top
  in the order of its legend, which stands beside it, or under it where there
  is no room. Pointing at a part (`RingShareAt`) or its legend row lights it
  and names it in the middle. Amounts that are compared with each other and
  not parts of one total stay bars. A ring fills its column with its legend
  or stands in the column's middle, never alone at the page's edge.
- Figures that sum a page up are large numbers over small muted names, on
  columns they share with what stands over and under them.
- A share does not say of how many. Where shares of different totals stand
  under each other, such as win rates, each has a bar as long as its total,
  split into its parts, with the counts after it.
- A page of figures keeps its shape with little to show: places still to be
  filled are drawn faint, a figure without a value is a dash, and bars for
  one or two things stay short. With nothing to show at all, one message
  stands in the middle of the page.
- The parts of a page of figures answer each other. Pointing at one thing,
  such as a result, a champion or a map, keeps what belongs to it at full
  strength in the page's chart and lets the rest step back, and what is
  pointed at in the chart is marked in the lists. This fades; nothing moves
  for it.
- Pictures of maps and champions stand where they are the information, such
  as which match a bar is, and never as decoration beside a setting.
- Radii come from `Metrics` (window 12, list and card 10, control 7), so
  nested shapes stay concentric. Chosen tiles get a 2 px accent ring inside
  their edge.
- Type: body text and labels use Segoe UI Semibold; page and group titles,
  the main buttons, chosen segments, and emphasis use the bold
  `StrongFont()`. Explanations and footers are 0.86× the body size in
  `TextMuted`. Titles are sentence case; keep all caps for acronyms.
- Two facts are never told apart by a character between them, such as a dot,
  a dash, a slash or a bar. Each gets a place, a surface or a tone of its own:
  a fact about the row at the row's right end, a state in a pill, a figure
  in `Text` after its muted name. Facts that do share a line, such as a
  match's date and length, go in a `FactLine`, which keeps room between them
  and gives each its tone, the one that matters most the strongest. A tooltip
  gives each fact its own line. Only a figure written that way keeps its
  characters: kills / deaths / assists, a score, a clock out of its length.
- Panels drawn over the game (stats panels, the scoreboard, status bars,
  pickers, toasts) share one material through `PushHudStyle`: the window
  surface at the player's opacity with a faint light edge and no title bar.
  Numbers the player reads during play are bold.
- Panels that read as a table of players, such as the scoreboard and Match
  Ledger's cards, take the scoreboard's look from `HudCard` instead: a dark
  slab with darker bands for its header and footer, rows tinted by team with
  a rail naming the team, tracked capitals for a card's name only, and
  numbers coloured by what they count. A card runs out along its footer and
  fades.

## Motion

- Motion should feel alive but settle cleanly: critically damped springs
  (`Spring`) or eases that never overshoot (`SmoothAnimation`), and
  `InteractionScale` for press feedback. The switch knob stretches toward its
  destination while held; sliding selections move under their labels. Dock
  icons are the exception: a press squashes them on a softer spring that
  rebounds with a small bounce, since the press itself set them moving.
- The menu fades in and out and can be reopened halfway. Something that
  enters from an edge leaves through the same edge. Floating panels and
  tooltips fade in.
- Wheel scrolling glides (`PrepareSmoothScroll`), and a new target mid-glide
  continues from the current motion.
- A new page rises a short way as it fades in, up from the dock. Dock icons
  magnify on a critically damped spring around the pointer, and the point
  under the pointer stays where it is while they grow. A dragged icon
  follows the pointer, the others glide aside to open its new place, and
  once let go it glides into that place.
- A page of figures comes up drawing them: a ring is drawn round from the
  top while its figures count up with it, and bars grow to their length one
  after the other, inside the room they end in and done well within a
  second. A list sorted anew grows its bars again. With `ReduceMotion` all of
  it stands at its end at once.
- The interface size follows its slider while it is dragged. The menu zooms
  about the pointer, so the knob or segment under it stays there, and once
  let go a menu that sticks out past the screen slides back onto it. One
  that is too large for the screen shrinks to fit, and grows back once there
  is room.
- Escape, or B on a gamepad, closes what was opened last: a text field lets
  go of the keyboard, then a pop-up closes, then the menu. A page that has
  something of its own to leave, such as a full-screen view, claims the key
  every frame with `ImGui::SetKeyOwner(ImGuiKey_Escape, id)`. An editor shown
  while the menu is closed, such as a panel being moved, ends on Escape as on
  Done, and its product keeps the key from the game in `handleWndProc`.
- Never animate a size or position that pushes other content; reveals fade.
  A list row that opens in place onto its details is the one exception: it
  grows on an ease that leaves at once and lands softly without overshoot,
  its own bars and icons morph into the details (each piece shows only once
  clear of the row, so nothing doubles), and the rows below glide along.
  Only live states (a keybind waiting for input, recording, loading, signing
  in) may pulse; settled states stay still.
- Respect Windows' "Show animations" setting through `ReduceMotion`: use
  `SlideAnimation` for anything that moves, and let slides, glides, and
  stretches cut to their end while fades stay.

## Copy

- Plain statements in sentence case. Name things for what they do ("Record
  matches", "Drag on screen"), keep engine and OS jargon off public pages,
  and avoid marketing verbs, slogan-style contrasts, and em dashes used as
  sentence glue.
- Keep explanations to one short sentence, two at most, and only say what
  the label does not: a side effect, a limit, or a warning. A page subtitle
  is a few words. Empty states name what will show up, not how it works.
