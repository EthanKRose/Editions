# Manual checks

Things only Ethan can check. Each entry says what to do and what should happen. Real Word checks start in M4.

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
