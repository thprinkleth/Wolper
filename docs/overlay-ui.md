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
  of views and no `PageHeader`. Use it for pages of many figures read side by
  side, which fit above the dock and let only a long list scroll, and for
  settings laid out as rings, which show as many settings at once as fit.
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
  settles into the toolbar. On a page with views, the toolbar title also
  names the chosen view ("Performance · Boost") and opens a menu of the
  views; a view chosen there keeps the page scrolled just below its header,
  so the menu stays in reach.
- Settings are laid out either as rings, described under Rings, or in lists. A
  page uses one of the two throughout.
- Settings in lists live in sections (`BeginSection` / `EndSection`): rounded
  lists of rows separated by hairlines. A section title is the first line
  inside the list, in sentence case, with an optional "?" for a note about the
  whole list; nothing that belongs to a list or card sits loose above it. A
  footer below the list is only for a note every player must see.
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
- A switch row toggles from anywhere on the row. Actions that belong to a
  list, such as Add profile or Sign out, are `ActionRow`s in that list.
- An action on a list row that can't be undone, such as deleting a saved
  match, is a `HoldButton` rather than a second button asking to confirm: held
  for half a second it fills with the danger colour from its foot and acts, and
  let go early it empties again.
- Free-form content inside a list (a picker, a preview, a set of tiles) goes
  in `BeginBlock` / `EndBlock`. Content that is not a list goes in a card
  (`BeginCard`) under a `SectionHeader`.
- Dependent options sit indented under the option they depend on, inside the
  same list: `BeginReveal` when they only exist while it is on, or an indent
  of `Metrics::RevealIndent` (with `BeginDisabled` when they should stay
  visible but greyed out). A status line's text starts at the same indent, so
  actions on what it describes, such as Sign out, line up under it.
- Recording a key opens a sheet in the middle of the screen over a dimmed
  backdrop. It names the action, shows the key being replaced, and offers
  Cancel and, for feature keys, Remove key; Escape cancels.
- A product can ask how a new player wants it set up the first time its page
  shows, with `SetupSheet` after the page is drawn: a few rows of
  `ChoiceCard`s, or `DialOption`s where the page is made of rings, over the
  menu, blurred behind it, that apply as they are picked, and one Done. Only
  what the player had before stays a choice next to the presets, so nothing
  they set up is lost; it saves that the sheet was answered and never opens
  again.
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
- Every scrolling area ends with `ScrollAffordance`: a slim bar on its right
  edge, always shown while there is more to see and draggable, and fades
  where content continues past the edge.

## Rings

A ring page has no lists, cards, or boxes: its settings stand on the page in
columns, and space and titles group them.

- A ring means one of two things: something the player sets, or a whole split
  into its parts. Figures are numbers, time is lines or bars, pictures stay
  square, and keys stay keycaps. A page has at most one split ring.
- The ring shows the kind of setting. A switch is a disc, filled while on. A
  choice is a ring cut into as many parts as there are options, the chosen one
  lit. An amount is an arc with a gap at the bottom, filled as far as the
  value.
- The few settings that decide the most are dials at the top of the page
  (`DialSwitch`, `DialChoice`, `DialAmount`, `DialButton`, or `DialOption` for
  one of a few presets), each with its value or an icon inside and its name
  under it. Keep them to about six.
- Everything else is a small ring with its name beside it and its value after
  the name in the accent (`RingSwitch`, `RingChoice`, `RingAmount`, and
  `RingButton` for a picker of its own), under a group title from `BeginRings`.
  Lay the groups out in as many columns as the width takes, so a wide window
  shows every setting without scrolling. Names are a few words, since they are
  what the player scans.
- The help shows on hover anywhere on the ring or its name, with no "?". Only
  a group's title carries one, for a note about the whole group. What a
  setting is doing right now (`RingStatus`) stands under the help; a warning or
  work in progress also marks the name, so it is seen without hovering.
- A click flips a switch. A choice opens its options around the ring, and a
  small amount opens as a large dial, both over the dimmed menu; a dial on the
  page turns in place. Escape or a click beside it closes them.
- Dependent settings stand under the one they depend on, in by `RingIndent`,
  greyed out while it is off.
- `ViewHeader` names the page with its views as words beside the title, and
  `RingWords` is a choice of one from a few words in a row, such as what a
  chart shows. Search finds rings, dials, and views by themselves, as it does
  rows.
- A split ring (`DrawRingShares`) has its total in the middle and its parts
  named beside or under it with their shares. Hovering a part or its name
  lights both and puts that part's numbers in the middle. The largest part
  takes the accent and the others greys.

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
- Radii come from `Metrics` (window 12, list and card 10, control 7), so
  nested shapes stay concentric. Chosen tiles get a 2 px accent ring inside
  their edge.
- Type: body text and labels use Segoe UI Semibold; page and group titles,
  the main buttons, chosen segments, and emphasis use the bold
  `StrongFont()`. Explanations and footers are 0.86× the body size in
  `TextMuted`. Titles are sentence case; keep all caps for acronyms.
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
- The interface size follows its slider while it is dragged. The menu zooms
  about the pointer, so the knob or segment under it stays there, and once
  let go a menu that sticks out past the screen slides back onto it.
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
