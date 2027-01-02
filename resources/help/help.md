# mdv Help

mdv shows Markdown files as finished pages. It only reads them, so nothing you
do here changes your files. This page is a Markdown file too.

A quote whose first line is `[!NOTE]`, `[!TIP]`, `[!IMPORTANT]`, `[!WARNING]`
or `[!CAUTION]` shows as a callout, the way GitHub shows it.

## Open a document

- Choose **File → Open**, or press `Ctrl+O`.
- Drop files from your file manager onto the window.
- Click a link to another file in a document. It opens in a new tab. Links to
  websites open in your browser.
- To see where a link goes before you click it, rest the pointer on it. A link
  that opens in your browser has a small box and arrow before its address,
  one to another file a page, and one to a place on the same page a bookmark.
  A site's name, up to the first `/`, is always shown whole.
- Start mdv with file names: `mdv notes.md todo.md`. To open one at a heading,
  add `#` and the heading in small letters, with hyphens for its spaces:
  `mdv notes.md#next-steps`.

**File → Open Recent** lists what you had open before. **Reopen All** at the top
of that list brings every one of them back, and `Ctrl+T` brings them back one at
a time, the most recent first.

mdv never goes online, so pictures that are stored on a website don't show.

## When a file changes

When an open file changes on disk, mdv shows the new version by itself. The color
of the name on its tab tells you what happened:

| Tab name | What it means |
| --- | --- |
| Green | The file was updated while you were on another tab. The color goes away when you look at it. |
| Red | The file was deleted. The page stays open, showing what the file last held. |

With only one document open there are no tabs. Its path, at the bottom left of the
window, turns red when the file was deleted.

Point at a tab to see the same thing in words. To turn the colors off, go to
**File → Preferences** and clear **Show status colors**.

To stop one document from updating by itself, right-click its tab, or the page
itself, and turn off **Watch for changes**. You can still bring it up to date
yourself with **View → Reload**.

## Change a document

mdv shows a document and leaves the writing to another program. Choose **File →
Open in Editor**, press `Ctrl+Shift+E`, or click the page with the middle mouse
button, and the document opens in one. Each time you save there, mdv shows the
new version.

mdv uses the program your system has for editing Markdown, or else the one it
has for plain text. To use another, name it under **External editor** in
**File → Preferences**.

The Flatpak version of mdv can't start other programs, so it has no **Open in
Editor** and no **External editor** in Preferences.

## Find your way around

- **Outline:** choose **View → Show Outline**, or press `F9`, for a list of the
  headings. Click one to go there. Right-click the top of the list to move it to
  the other side of the window.
- **Find:** press `Ctrl+F`. The buttons in the box match upper and lower case,
  whole words, or a regular expression. `Esc` closes it.
- **Top and bottom:** press `Ctrl+Home` or `Ctrl+End`.
- **Properties:** some documents begin with a block of details such as a title
  and a date. mdv shows it as a panel above the text. Click the panel's first
  line to open or close it. A detail that holds others has an arrow of its own
  and opens the same way. Turn it on or off with **View → Show Properties**.
- **Footnotes:** a small raised number in the text marks a note. The notes
  are at the end of the document, behind a line that says how many there are;
  click it to open or close them. Click a number to go to its note, and the
  arrow after the note to come back. Rest the pointer on a number to read the
  note where you are, or on an arrow to see the words it goes back to.
- **Copy code:** point at a code block and click the button in its corner.
- **Find the file:** the bottom left of the window shows where the document is
  kept. Click it to copy that. To open the folder it is in, click it with the
  middle mouse button, or right-click it and choose **Open Containing Folder**.
  In a narrow window its first folders are left out; what is copied is always
  the whole of it.
- **How long something is:** select some text, and the bottom right of the
  window shows how many words and characters it is, code included.

## Full screen

Press `F11`, or choose **View → Full Screen**, to fill the screen with the page
you are reading. `Esc` or `F11` brings the rest of mdv back, and so does
**Leave Full Screen** when you right-click the page. The scroll bar shows while
you scroll or move the mouse.

To start that way, run `mdv --fullscreen notes.md todo.md`. The last file is the
one you see.

## Tabs and splits

Tabs appear when you open a second document, or split the window.

- Drag a tab to reorder it, or drop it at the edge of the page to split the
  window.
- Choose **View → Split Right** or **Split Down** for two groups of tabs side by
  side.
- Drag a tab onto another group to move it there. Over a row of tabs, a line
  shows where it will land.
- Press `F8` to pin the document you are reading, or right-click a tab or the page
  itself. The commands that close several tabs leave pinned ones open. A pinned
  tab stays in its group.

mdv stays open when you close the last document. The window is empty until you
open another one, and `Ctrl+T` brings back the one you closed.

## Change how it looks

Choose **File → Preferences**, or press `Ctrl+,`, to pick a theme and fonts. On
a Mac, it is in the **mdv** menu. Inside it, `Ctrl+Tab` goes to the next page
and `Ctrl+Shift+Tab` to the one before; on a Mac those are `⌘}` and `⌘{`. mdv
follows your system's light or dark setting, with one theme for each. Turn off
**Follow system color scheme** to use one theme all the time.

You can also make your own theme: choose **Make your own theme…** under the theme
picker. It opens the [theme maker](https://m-d-v.app/themes/create/) in your
browser, where you change the colors and watch a preview follow along. Download
the theme, then choose **Import** in **File → Preferences** to add it.

If mdv doesn't color the code in a language you use, you can
[add the language](https://github.com/gesslar/mdv/blob/main/docs/GRAMMARS.md):
under **Languages** in **File → Preferences**, choose **Import**. To take one out
again, select it and choose **Remove**, which deletes its file.

Your themes and languages are kept in the folder shown under **Custom content**
in **File → Preferences**. Choose **Open** to see what is in it, or **Browse** to
use a different folder. Files already in the old folder stay where they are.

To change the text size, hold `Ctrl` and scroll, or use the zoom buttons at the
bottom right. Click the percentage between them to go back to 100%.

Preferences also sets whether documents open with the outline and the properties
showing and their footnotes listed, and whether mdv glides or jumps when you go to another place in a
document (**Smooth jumping**).

## Keyboard shortcuts

On a Mac, press `⌘` where this page says `Ctrl`. Where a key differs there, the
menus show the right one.

| To do this | Press |
| --- | --- |
| Open a document | `Ctrl+O` |
| Open the document in an editor | `Ctrl+Shift+E` |
| Reopen the tab you closed last | `Ctrl+T` |
| Reopen all recent documents | `Ctrl+Shift+T` |
| Close the tab | `Ctrl+W` |
| Close all tabs in the group | `Ctrl+Shift+W` |
| Close all tabs | `Ctrl+Alt+Shift+W` |
| Next tab | `Ctrl+PgDown` |
| Previous tab | `Ctrl+PgUp` |
| Move the tab right | `Ctrl+Shift+PgDown` |
| Move the tab left | `Ctrl+Shift+PgUp` |
| Pin or unpin the tab | `F8` |
| Show or hide the outline | `F9` |
| Split right | `Ctrl+\` |
| Split down | `Ctrl+Shift+\` |
| Reload the document | `Ctrl+R` or `F5` |
| Full screen, on or off | `F11` |
| Find | `Ctrl+F` |
| Next match | `F3` |
| Previous match | `Shift+F3` |
| Zoom in | `Ctrl++` |
| Zoom out | `Ctrl+-` |
| Reset zoom | `Ctrl+0` |
| Preferences | `Ctrl+,` |
| This page | `F1` |

## Something not right?

[Report a problem](https://github.com/gesslar/mdv/issues) on GitHub. **Help →
About mdv** shows which version you have. On a Mac, it is in the **mdv** menu.
