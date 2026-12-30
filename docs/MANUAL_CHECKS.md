# Manual checks

Things to check by hand on a real computer. Each entry says what to do and what should happen. Real Word checks start in M4.

| Since | Do this | Expected | Result |
|---|---|---|---|
| M0 | Open `build/debug/Editions.app` and look at the menu bar | An Editions menu with Quit Editions | |
| M0 | Press Cmd+Q | The app quits | |
| M2 | Type `caf`, hold the E key until the menu opens, press 2. Then Cmd+Z | `caf` and an e with the accent of number 2, no plain e left over. Undo brings back the plain e | |
| M2 | U.S. keyboard: press Option+E, then E. Then Option+E, then X | First an underlined accent, then `é`. Then an accent and an x (`´x`), nothing twice | |
| M2 | System Settings, Keyboard, Input Sources: add Japanese (Romaji). In the middle of a line type `kanji`, press Space until a list opens, press Return. Then Cmd+Z | Underlined text that pushes the rest of the line along; the list is directly below the text; Return keeps the text once; one undo removes all of it | |
| M2 | With Japanese, type `watashihagakusei`, press Space, then the Right arrow | The part that is being converted has a color behind it and a thicker line; the arrow moves on to the next part | |
| M2 | Add Pinyin (Simplified). Select a word, type `nihao`, press Space. Again, but press Esc instead of Space | The two characters take the place of the word. With Esc the word is back | |
| M2 | With Pinyin type `nihao` and, before Space, click in another paragraph. Again, but switch to another app instead | The letters stay in the text once, where they were typed | |
| M2 | System Settings, Keyboard, Text Replacements: replace `omw` with `On my way!`. Type `say omw` and a space. On a new line type `say omw`, press Shift+Left twice, then type a space | First `say On my way! `. The second time, either the space takes the place of `mw`, or `On my way!` that of all of `omw`; never a mix such as `say oOn my way!` | |
| M2 | Windows, Japanese input: type and commit a word, put the caret behind it, press the conversion key (Henkan, or Win+/), choose another reading | The new text takes the place of the word; it is not added behind it | |
| M2 | Select text with a bold word, Cmd+C. Paste into TextEdit. Then Cmd+V in Editions, and Cmd+Shift+V | TextEdit gets the plain text, line by line. Cmd+V keeps the bold, Cmd+Shift+V does not | |
| M2 | Copy in Editions, then copy a paragraph with a heading in a browser, go back and press Cmd+V | The text from the browser, without formatting, not what was copied before | |
| M2 | Copy in Editions, quit it, open it again, press Cmd+V | The plain text | |
| M3 | Cmd+Ctrl+Shift+4, take a part of the screen, Cmd+V in Editions | The picture is there within a second, and typing goes on meanwhile | |
| M3 | Drag two photos from Finder onto the page. Then Cmd+Z | A caret shows where they will go; both go in; one undo removes both | |
| M3 | Click a photo, drag a corner, then a side. Drag again and press Esc | The corner keeps the proportion, the side does not; Esc leaves the size as it was | |
| M3 | System Settings, Appearance, Dark. Look at the toolbar, and at Format, Paragraph | All icons and the boxes to check are easy to see | |
| M3 | Set a word in bold and red, press the paint brush in the toolbar, drag over another word | The other word looks the same; the next drag only selects | |
| M3 | Cmd+F, type a word in Japanese or Chinese with its input method, press Return | The word appears once in the box; Return goes to the first match | |
| M3 | Turn on VoiceOver (Cmd+F5) and go through the toolbar, the font dialog and the find bar | Each control says its name and state | |
| M3 | Insert a table with the grid in the toolbar, drag a border between two columns, then press Tab in the last cell | A line follows the mouse, the column changes when you let go; Tab adds a row | |
| M3 | Double-click above the text, type a header, put a picture in and drag its corner, press Esc | The text is paler meanwhile; the picture follows; Esc goes back to the text | |
| M3 | In a header, type a word in Japanese or Chinese with its input method | It appears once, on all pages | |
| M3 | In a table press F8 (with fn on most Macs), then Cmd+Z; look at the menus Table and Page | A row is added and goes again; the menus show their keys | |
| M3 | VoiceOver on the table grid, the bar for headers, the table dialog and the page setup | Each control says its name and state | |
| M4 | Open a few of your own Word documents, next to the same ones in Word | Text, lists, tables, pictures and headers look alike; a bar names what is kept but not shown | |
| M4 | Print a document with the system dialog, all pages and then pages 2 to 3, on paper and to "Save as PDF" | The right pages come out in full size | |
| M4 | Print 100 pages and press Cancel | Printing stops | |
| M4 | "Open with" Editions a .docx in Finder, while it runs and while it does not; drag one onto the page and onto the toolbar | It opens each time, in one window | |
| M4 | With VoiceOver open a file with content that Editions does not know | The bar is read out | |
| M4 | Change a document, close its window, and press Cmd+Q while the question shows; once more with Quit from the Dock | The app stays until you answer, then quits | |
| M4 | Log out of macOS with a changed document open, and press Cancel in the question of Editions | The log out stops and the text is there | |
| M4 | Open in Word, saved by Editions: a new document; one of your own files with a word changed; one with tracked changes, a comment, a footnote and a picture | Word opens each without offering to repair it, and shows the same | |
| M4 | Type for a minute, force Editions to quit (Activity Monitor or Task Manager), start it again; also with a document from a file, and with the power button | A dialog offers the text, without at most the last 15 s or so | |
| M4 | The recovery dialog with a screen reader | The list, the buttons and "Opening…" are read out | |
| M4 | Two changed documents, one closed with "Don't Save", then a forced end | Only the other one is offered | |
| M4 | Download the disk image from CI with a browser, install it, open it | The warning and the way around it are as in README; then it starts | |
| M4 | Right-click a .docx, Open With | Editions is in the list; a double click still opens Word | |
| M4 | The same two on Windows, if one is at hand; then uninstall | As in README; after uninstalling, Editions is gone from "Open with" | |
| M4 | On Ubuntu with Wayland: install the package, open a file, print | A window with a frame; the printers are there | |
| M4 | Copy a paragraph with bold text, a colour, a list and a small table in Editions; paste it into TextEdit and into Word. Copy again, quit Editions, and only then paste | The formatting is there both times, and nothing of the rest of the document | |
| M4 | Copy formatted text with a list and a link in TextEdit and in Word, paste it into Editions, press Cmd+Z | It looks the same; one undo takes it away | |
| M4 | In Word copy text with a footnote, then a picture alone; paste each into Editions | The text, with "Left out: notes (1)."; the picture, no empty line | |
| M4 | Copy Chinese or Japanese text in Word, and on Windows in WordPad; paste it | The characters are right | |
| M4 | Save a document twice onto a USB stick, onto a network share and into a synchronised folder (iCloud, OneDrive), on Windows too | Each save works, the file opens again, and nothing else is left in the folder | |
| M5 | On macOS, Windows and Linux press Ctrl+Shift+Return, Shift+F11, Alt+Shift+Return, Ctrl+F11, Ctrl+Shift+F11, Ctrl+Shift+F9, Shift+F7, Ctrl+Shift+F7, Ctrl+Alt+F, Ctrl+Shift+F6, Shift+F6 and Ctrl+Shift+F5 (Cmd for Ctrl on macOS) | Each does what its menu says; the system takes none of them |
| M5 | On Windows with a Hungarian keyboard press AltGr+F, and AltGr+F on your own layout | "[" is typed on the Hungarian one; where the key types nothing, a footnote is made |
| M5 | Rest the pointer on a grey Merge Cells, in the menu Table and the context menu | The reason shows; the menu bar of macOS may not show it |
| M5 | With VoiceOver go through the Columns dialog and its table of widths | Each field says its name; arrows move in the table, typing edits, Tab leaves |
| M5 | Right click, and the Menu key or Shift+F10, on Windows and Linux | The context menu opens at the pointer, and at the caret |
| M5 | Open a Word document with pictures beside, above, in front of and behind the text, next to the same one in Word; print it and export it as PDF | The pictures stand at about the same places and the text goes around them; paper and PDF show what the window shows |
| M5 | Click pictures that lie over one another, and one behind the text on a line, beside its letters, where no line is, and on a line with Ctrl (Command) | The one in front is selected; on a line the caret comes, but with Ctrl the picture is selected |
| M5 | Select a picture in a line, then Format, Wrap Text, each choice | It stays where it was, and the frame around it |
| M5 | In a long document drag a picture that the text goes around: on its page, past the edges, and held below the window to another page; once press Esc instead of letting go | A frame follows without stutter and the view scrolls; the picture is where the frame was, the text goes around it; one Cmd+Z takes it back |
| M5 | Select such a picture, hold an arrow key, then Shift and an arrow key; press Cmd+Z once | It moves smoothly by small and larger steps; one undo takes all of it back |
| M5 | Put a picture behind the text; click on a word over it, then Cmd+click there (Ctrl on Windows and Linux) | The first puts the caret in the word, the second selects the picture |
| M5 | With VoiceOver select a picture with Shift+Right and move it | Nothing is announced yet for the move; note what is missing |
