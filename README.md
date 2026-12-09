# Step Recorder

A Qt 5 / C++ step recorder for validation teams, in the spirit of the Windows
*Problem Steps Recorder* (PSR). Every mouse click, keyboard shortcut and piece of
typed text becomes a numbered **step** with a description and a **screenshot**
or a short **animated GIF**. You can review the steps, add notes and comments,
and export an HTML report to attach to a test report or bug ticket.

## Features

- **What to record**
  - *Entire screen*: all monitors.
  - *Monitor where each action happens*: only the screen that was clicked.
  - *One program*: pick a window from the list. Only actions in that program
    (same process, including its dialogs and menus) are recorded. Each picture
    is cropped to the program's window.
- **Capture mode**
  - *Screenshot per step*: a full-resolution PNG with the click highlighted.
  - *Animated GIF per step*: a short clip from *N* s before to *M* s after each
    action, with the mouse cursor and a click marker drawn in. Frame rate,
    duration and width can be set in **Settings**.
- **Brief description for every step**: a short one-line summary generated
  automatically from the clicked control. It is used in the step list, the
  report's table of contents and each step's heading. Edit it in the **Brief** field.
  - Buttons, links, menu items: `Click the "Save" button`, `Click "File" menu item`
  - Combo boxes, with the text they show: `Open the "Country" combo box (current value: "France")`.
    Picking from the list gives `Select "Germany"`.
  - Check boxes / options / tabs / fields: `Check "Remember me"`, `Select the "Express" option`,
    `Open the "General" tab`, `Click in the "User name" field`
  - **Controls without a readable name** (icon-only toolbar buttons, custom-drawn
    widgets) are shown with **their picture**: `Click the [icon] button`, where
    `[icon]` appears as the cropped image of the button in the list and the report.
    You can move or remove `[icon]` when editing the brief.
  - Keyboard: `Type "john.doe" in "Login"`, `Press Ctrl+S`
- **Detailed description** under the brief, like PSR's, e.g.
  `Left click on "Save" (button) in "Untitled - Notepad" (notepad.exe)`.
  On Windows the clicked control's name and type come from the Windows
  accessibility API (MSAA, which also covers UI Automation based apps).
- Double-clicks are merged into one step. Drags show an arrow from start to drop point.
- **Keyboard**: typed text is grouped into one step (`Typed "john.doe[Tab]secret[Enter]"`).
  Shortcuts get their own steps (`Pressed Ctrl+S`). Turn on **Hide typed text**
  to replace characters with `•` when typing passwords.
- **Comments on every step**: select a step and type in the **Comments** box
  under the preview (Ctrl+Enter or *Add comment*). A step can have any number
  of comments, each with a time stamp.
  - Double-click a comment (or click *Edit*) to change it; *Delete* removes it.
  - You can comment while recording: the newest step is selected
    automatically, and typing in the recorder never creates steps.
  - The step list shows how many comments each step has (💬 2 comments).
  - Text you typed but did not add stays with its step. Export asks whether to
    add it, so nothing is lost.
- **Comment Step** inserts a separate step made of a screenshot and your text,
  for things that are not a click (like PSR's *Add Comment*).
- **Pause / Resume** and **Delete Step**.
- Clicks on the recorder's own window are never recorded.
- **Export**
  - *Export HTML*: one self-contained `.html` file with all images embedded.
    Easy to attach to a ticket or send by e-mail.
  - *Export Folder*: `index.html` plus `images/step_001.png|gif`...
  - The report header lists title, tester, application under test, description,
    date and duration, OS, computer name and screen layout.
  - Each step shows its comments under the heading. The step list at the top
    shows the comment count per step.

## Building

Requirements: Windows 10 or later, **Qt 5.10 or newer** (Qt 5.15 recommended) with
the Widgets and Concurrent modules, CMake ≥ 3.13, and **MSVC** (2017 or newer).
32-bit and 64-bit builds are both supported.

With Qt Creator, choose a matching kit (for example *Desktop Qt 5.15.2 MSVC2019
32bit*), open `CMakeLists.txt`, and build. From the command line, use an
*x86 Native Tools Command Prompt for VS*:

```bat
cmake -S . -B build -G "Ninja" -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:\Qt\5.15.2\msvc2019
cmake --build build
C:\Qt\5.15.2\msvc2019\bin\windeployqt build\StepRecorder.exe
```

`windeployqt` copies the Qt DLLs and plugins next to the executable, including
the `imageformats\qgif.dll` plugin that the in-app GIF preview needs. Copy the
folder to the test machines; no installation is required.

**32-bit builds** are linked with `/LARGEADDRESSAWARE`, so on 64-bit Windows they
can use 4 GB of memory instead of 2 GB. Screenshots are kept PNG-compressed in
memory (about 0.3 MB per step instead of 8 MB or more), so long sessions fit easily.

## Usage

1. Choose **Record:** *Entire screen*, *Monitor where each action happens* or a
   program window. Click ⟳ to refresh the window list.
2. Choose **Capture:** *Screenshot per step* or *Animated GIF per step*.
3. Click **Start Record** and run the test scenario.
4. Comment on any step from the **Comments** box, during or after recording.
   Use **Comment Step** to insert a standalone comment, and **Pause** for actions
   that should not be recorded.
5. Click **Stop**, then review the steps. Adjust the **Brief** description and
   add or edit comments as needed.
6. Click **Export HTML** or **Export Folder**, then fill in the title, tester,
   application and description.

## Project layout

```
src/
  main.cpp               application entry point
  MainWindow.*           UI: toolbar, options bar, step list, preview, notes
  Recorder.*             core logic: input -> steps, screenshots, GIF buffering
  GifEncoder.*           dependency-free animated GIF writer (median-cut palette,
                         LZW, inter-frame delta/transparency for small files)
  ReportExporter.*       HTML report (single file or folder)
  Dialogs.*              settings and report information dialogs
  InputHook.h            global mouse/keyboard hook interface
  Platform.h             window list, window under cursor, screen grab, UI element name
  platform/*_win.cpp     Windows: WH_MOUSE_LL / WH_KEYBOARD_LL hooks, BitBlt, DWM, MSAA (oleacc)
```

## Notes and limitations

- **Elevated programs (Windows)**: Windows blocks hooks in a normal process from
  seeing input sent to programs that run as administrator. To record such a
  program, run Step Recorder as administrator too.
- A 32-bit recorder can record 64-bit applications (and vice versa): the
  low-level hooks and accessibility queries work across bitness.
- **High-DPI**: the app works in physical pixels (`AA_DisableHighDpiScaling`)
  so that hook coordinates, window rectangles and screenshots match on
  mixed-DPI multi-monitor setups. As a result, the recorder's own UI is not scaled.
- **UWP / Store apps** are all hosted by `ApplicationFrameHost.exe`. In
  *one program* mode, choose their window from the list as usual.
- **Animated GIF mode** keeps the last few seconds of the screen in memory.
  It uses more CPU than screenshot mode; lower the frame rate in **Settings** if needed.
- Keyboard input is recorded system-wide (filtered to the target program in
  *one program* mode). Use **Hide typed text** or **Pause** when typing secrets.
