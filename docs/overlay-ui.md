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
  places at the end.
- Every page shows in the same window, 1600 by 900 unless the player gave it
  another size. A larger interface size or a smaller screen shrinks it to fit,
  and it goes back once there is room. A zoom button beside the close button
  glides it to the screen's height and back (double-clicking the empty toolbar
  does the same), the bottom-right corner carries a visible grip, and every
  edge resizes.
- A page opens with `PageHeader`, which stands in the toolbar, so it stays
  while the page scrolls: the product's master switch as a ring where it has
  one, the title, and the page's views as words. It is the page's only level
  of navigation, and no sentence explains the page.
- The toolbar carries a search button (Ctrl+F) that finds a setting on any
  page by words of its label, its section, its page or view, and its help,
  forgiving one mistyped letter. It opens as the field alone. A result shows
  its page's dock icon, its label, and under it the way to it as steps with
  an arrow head between them (page, view, section). At its right a result
  carries the setting's own control (switch, choice, amount, key), so the
  setting changes there; a control wider than about three fifths of the
  result is left to its page. Choosing a result opens its page and view,
  scrolls to the row and lights it for a moment. The keys work the chosen
  result's control: Space flips a switch, and the left and right arrows set
  a switch off and on, move to the next choice, or move an amount a fiftieth
  of its range. A key goes to the control, and not into the field, once the
  typing has paused for 0.4 seconds or the result was chosen with the up
  and down arrows or the pointer; a bar then marks the result. A key struck
  in the flow of typing is text, and so is a space the chosen result's own
  label goes on with ("death" before "Death recap") unless the result is
  marked. Rings, dials and `PageHeader` views are found by themselves: while
  the search is open each page is drawn once a view out of sight for its
  settings to be read. A page whose views are not settings can leave them out
  while `ReadingForSearch` is true. A page that shows the settings of one
  chosen thing at a time draws those of all of them while it is read, and
  chooses the one `SearchWants` names.
- A result's control is the page's: the page is drawn inside a window the
  size of the control and scrolled to it, once a frame for each result, so
  what the page does on a change happens. `ReadingForSearch` is true then
  as well, and the page is laid out very tall. A setting drawn with
  `UiWidgets` needs nothing for it; keep what a page does while
  `ReadingForSearch` is true cheap.
- Recording a key opens a sheet in the middle of the screen over a dimmed
  backdrop. It names the action, shows the key being replaced, and offers
  Cancel and, for feature keys, Remove key; Escape cancels.
- A product can ask how a new player wants it set up the first time its page
  shows, with `SetupSheet` after the page is drawn: a few rows of
  `DialOption`s over the menu, blurred behind it, that apply as they are
  picked, and one Done. Only what the player had before stays a choice next to
  the presets, so nothing they set up is lost; it saves that the sheet was
  answered and never opens again.
- Setting a panel up on the player's whole screen closes the menu meanwhile.
  The panel shows real numbers there, a bar beside it has Cancel and Done, and
  both go back to the page it was started from (`ProductExtension::ReopenMenu`).
- A page with keys or mouse actions of its own shows each where it acts, not
  in a tooltip: a keycap at the end of the action's row, and the mouse's
  buttons under the surface they work on, lit while held. The page takes its
  keys from the window's messages (`handleWndProc`) while it has the keyboard,
  so the game does not act on them too, and leaves letters alone: they are the
  game's abilities.
- Every scrolling area ends with `ScrollAffordance`: a slim bar on its right
  edge, always shown while there is more to see and draggable, and fades
  where content continues past the edge.

## Layout

- A page stands on one grid of up to four columns (`PageGrid`): four at the
  menu's own size, three and two in smaller windows. Everything on it starts
  at a column and is a whole number of columns wide (`Grid::Span`), and what
  stands side by side ends at one line. `BeginRegion` lays content out in a
  column.
- Nothing is in a box. Things stand on the page, grouped by space and a title,
  and a table's rows are parted by hairlines. A surface of its own is for what
  floats (sheets, pop-ups, windows over the game), for pictures, and for the
  controls themselves.
- What the page is about comes first and takes the most room: the picture, the
  chosen match, the chart. The settings that decide the most stand beside it
  or at the top, the rest follows in groups (`BeginGroups`, which fills the
  shortest column). Related things stand next to each other.
- At the menu's own size a page ends above the dock without scrolling where it
  can. `PageRoom` says how tall content can be for that; a picture or chart
  takes the height that is left. Only long lists scroll, in place, and their
  own area ends at the same line as what is beside it.
- Free room at the end of a page is fine; holes in the middle of one, or a
  control far from its name, are not. Never stretch or add something only to
  fill.
- A preview has the proportions of what it shows. What it shows on the
  player's screen has the size it has there, times the preview's scale.
- Sizes come from the width given and from the content in the same frame, never
  from what was measured the frame before, or the page shakes. Room for
  something that comes and goes, such as a status, is always kept.
- Text is never cut to fit where the page has room. Where a name can be too
  long, such as a player's, it is shortened with "…" and whole on hover.
- A page with nothing to show yet says what will show up and offers the one
  step that gets there (`EmptyState`), in the place where it will stand. Its
  settings stay in reach.
- An action that can't be undone, such as deleting a saved match, is a
  `HoldButton` rather than a second button asking to confirm: held for half a
  second it fills with the danger colour from its foot and acts, and let go
  early it empties again.
- Actions on a thing stand on its title line at the right (`TitleLine` with
  `SmallButton`s). A page has at most one primary button. A button says itself
  what its press did where nothing else shows it, as `CopyButton` does.

## Rings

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
  under it, between `BeginDials` and `EndDials`. The first one stands flush
  with the titles around it. Keep them to about six. A page of few settings can
  have all of them as dials. Dials that belong to different moments or places
  stand in groups of two or so under the names of those.
- Everything else is a small ring with its name beside it and its value after
  the name in the accent (`RingSwitch`, `RingChoice`, `RingAmount`,
  `RingColor`, and `RingButton` for a picker of its own), under a group title
  from `BeginRings`. Names are a few words, since they are what the player
  scans.
- A key is a keycap with what it does beside it (`RingKey`), and something to
  read among settings is a muted name with its value (`RingFact`). Keys that
  work anywhere are on the Keybinds page, which lists every product's
  (`renderKeybinds`) and draws them on the player's keyboard; a page repeats
  one only where it is part of what the page is about.
- The help shows on hover anywhere on the ring or its name, with no "?". Only
  a group's title carries one, for a note about the whole group. What a
  setting is doing right now (`RingStatus`) stands under the help; a warning or
  work in progress also marks the name, so it is seen without hovering.
- A click flips a switch. A choice opens its options around the ring, and a
  small amount opens as a large dial, both over the dimmed menu; a dial on the
  page turns in place. Escape or a click beside it closes them. A preview of
  what the rings change stays lit meanwhile (`KeepLit`).
- Dependent settings stand under the one they depend on, in by `RingIndent`,
  greyed out while it is off.
- `RingWords` is a choice of one from a few words in a row, such as what a
  chart shows, and `WordSwitch` a word that is on or off by itself among the
  tools over a table. `Segmented` is only for tools changed over and over
  while working, such as a brush's size or the playback speed.
- A split ring (`DrawRingShares`) has its total in the middle and its parts
  named beside or under it with their shares. Hovering a part or its name
  lights both and puts that part's numbers in the middle. Each part has a
  colour of its own from `Palette::Hue`, and what is left over is grey. Where
  pictures tell the parts apart already, such as ability icons, the largest
  takes the accent and the others greys.

## Look

- Surfaces are untinted greys that get lighter as they come forward: the
  near-black page, controls, then the dock, pop-ups, tooltips, and sheets.
  Pop-ups, the dock, and the window carry a faint light rim (`Palette::Rim`)
  that lifts them off the dark behind them; the menu, the dock, and sheets
  also float on a soft shadow (`DrawShadow`). Never put a surface inside
  another of its kind.
- Accent is for selection, focus rings, what a ring is set to, and the one
  primary action on a page. Chosen segments are a neutral lighter fill. Text
  on an accent fill uses `Palette::OnAccent`.
- Tones (`Success`, `Warning`, `Danger`, `Info`) mark state through a status
  dot, a notice icon, warning text, or a figure that is good, middling, or
  bad. Do not add side stripes, thick coloured borders, gradients, glows, or
  halos.
- Things that differ in kind have flat colours from `Palette::Hue`: the few
  modes a page can be in, the moments of a match, the parts of a whole. One
  thing has one colour everywhere it shows, and a colour that says nothing is
  left out. `PushAccent` gives a page or a group the colour of what it is set
  to or belongs to, its titles too.
- A picture is there because it is the information: the map and the champion of
  a match, an outfit, a preview of what a setting changes. A page of settings
  has none that only decorate it.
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
  `InteractionScale` for press feedback. Sliding selections move under their
  labels. Dock icons are the exception: a press squashes them on a softer
  spring that rebounds with a small bounce, since the press itself set them
  moving.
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
- The interface size follows its dial while it is turned. The menu zooms
  about the pointer, so the dial under it stays there, and once let go a menu
  that sticks out past the screen slides back onto it.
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
  sentence glue. The menu spells the British way: colour, centre, grey.
- Keep explanations to one short sentence, two at most, and only say what
  the label does not: a side effect, a limit, or a warning. Empty states name
  what will show up, not how it works.
