# Chat.asi v1.0 (internal build 23)

## Local changes after build 23

- Chat > Look > Message icons controls 20 icons independently of tab visibility. Ads, government, news, live and /anno start enabled. One icon is shown per line.
- Chat > Advanced lets you hide Copy color and Insert into chat independently. Insert places plain text at the cursor without sending. Emoji starts enabled on new installs.

- In Chat > Look, New messages defaults to Off. Fade, Slide and Rise animate incoming lines for 210 ms. Smooth (MessageAnimation=4) scrolls the whole chat up over 200 ms, revealing the new line from below. Motion is limited to four rows during bursts and stops when reading history.
- Left scrollbar appears on hover or while scrolled up by default. Chat open also shows it while typing. Always keeps it visible whenever the chat is drawn. Open chat and move over the left gutter to widen the bar. Click the track to jump or drag the thumb.
- Copy chat text, color and URL retry for up to half a second if the Windows clipboard is busy. A toast reports success or failure.
- In Chat > Channels, /N is optional and disabled by default (bit 4096). It sends with `/n` and collects Newbie questions and staff answers including yellow direct replies. The Helper staff channel still uses `/e`.
- Live keeps all NR reports. Ads keeps paid ads and adds reporter messages containing the whole word `vinde` or `cumpara` in the message body. User-defined filters can still add extra matches.

## Published version

Published 28 December 2026 as a standalone download at https://moduri.ro/chat-asi/ and https://moduri.ro/chat-asi/en/. The public GitHub README links to the download. Source stays private. Essential has the showcase in its gallery only. The Essential archive and launcher were unchanged.

The ZIP at posts/Chat-v1.0.zip contains the release binary, default Chat.ini and bilingual installation notes. SHA-256 `1efb61ed60ef817cf3e63c8a0daebd6042450afefe8a711f309214f3f4a07774`. The card uses posts/chat-asi-preview.mp4 and posts/chat-asi-full.jpg. Both galleries use essential/chat.mp4 from the chat-v4 recipe. The website and README commits are b54a9b8 and fea2312 respectively.

Build with `tools\deploy.ps1 -Mod chat -TargetDir <staging-game-folder>` after creating the staging folder's `modloader\ASI mods (by moduri.ro)` directory. Only the explicit chat target builds this prototype.

## Handoff for the next session

Version 23 is installed locally in Essential. Version 22 is saved as Chat.asi.p22.old and backed up with its settings under chat/obj/p22-*. Preserve Chat.ini when installing. A running game keeps its loaded version until the next launch.

- Version 23 recognizes B-Zone-style NR Name broadcasts as news in Live / News and Ads. Right-click a line and choose Copy color to get the base RGB. Paste #RRGGBB in a tab editor for a color match or append a space and a phrase to require both. Commas separate alternatives. Inline color tags do not change the base color. Check the context menu and filters in-game.

- Version 22 waits up to 1.5 seconds for the native editor to close after Enter before dropping a pending command. Tested delayed closure, cancellation, expiry and reload. Verify in-game by sending /fill once and reopening chat with /f. Only command names and counts are stored in [Suggestions] Usage.

- Version 21 accepts full 144-byte messages and 28-byte prefixes without a trailing zero. A full B-Zone row previously invalidated the entire history and exposed stock chat. All readers now use bounded views. Channels, Keywords and Scrollback tests passed, including a split ad followed by another message. Next check a long B-Zone ad in-game after restarting and confirm the custom timestamps stay visible.

- Version 20 checks Esc before reading history, keeps settings available on invalid snapshots, and releases cursor mode if the settings panel cannot draw. Chat.log records menu transitions and failures for the current launch only. Verify loss of focus, Esc, and switching menus in-game. The reported disappearance with cursor active was not reproduced.
- Version 19 adds /mods > Chat > Tab order. Move enabled channels with arrows. The strip, quick picker and Tab key use Chat.ini [Chat] TabOrder (stable channel IDs, Chat pinned first). Reset order preserves channel filters. Tested SMS after Staff, malformed order recovery and keyboard traversal. Verify live mouse interaction in-game.
- Version 18 adds Keywords (bit 1024, no send prefix) and an Edit button for every channel in /mods > Chat. Enter or Add saves comma-separated whole words and phrases, up to 12 per channel and 40 bytes per term. Matching ignores SA-MP color tags and ASCII case, and includes sender prefixes. Custom matches supplement the built-in rules. Chat.ini [Keywords] is shared across servers. Reset to Defaults keeps saved words. Remove individual entries in Edit.
- Channels, Keywords and Scrollback tests passed. Check keyboard focus, Ctrl+V, live filtering, quick picker and restart persistence in-game.
- Version 17 shows one file per session and displays the full chatlog path on two lines below the toggle.
- Version 16 adds an enable switch, 13 font choices, a thinner external link glyph and a Save session logs toggle in full settings. Enabled and SaveLogs default to 1. Disabling restores stock chat. Re-enable through /mods > Chat.
- SessionLog.h writes local timestamped .txt archives to Documents/GTA San Andreas User Files/SAMP/chatlog, including received private messages. No automatic deletion. Session boundaries use the chat object and repeated Connecting to ... messages. Check relog, /recon and two clients in game. Snapshot sampling can miss bursts beyond 100 native entries or identical full buffers.
- Scrollback.h keeps 5,000 received entries. Page Up/Down moves a page and the mouse wheel moves three lines while typing. tests/Scrollback.cpp passed duplicate, filtered, capacity, reconnect and file checks. Verify paging in-game with stock chat and custom chat.
- Marry uses /y and matches [Y] Name: message (church.inc). Walkie Talkie uses /WT on the strip. The field widens for enabled tabs up to the viewport limit, leaving space past the gear or squaring the shared corner. Arial Bold input is 16 logical pixels at the same field height. Check long drafts and click placement on the extended field in-game.
- Version 15 adds optional local emoji for :) :D ;) :( and <3, off by default in Chat settings. Copy and server text stay literal. Check two links on a single line with emoji before and after.
- Suggestions learn up to 64 recently submitted command names in Chat.ini [Suggestions] Usage, most recent first with counts. Verify /mycar 123 then /m and / after a restart. No argument should be persisted. Tab and explicit arrow selection should only complete. Enter without selection should submit. The fallback uses /sms. A local command that closes input can be learned even if the server rejects it.
- DESIGN-BRIEF.md covers a future Dialogs and TAB design comparison.
- Proposed tab editor in full settings only. Separate display name from outgoing command and incoming prefix, with sample matches before saving. Not implemented yet.
- The custom field uses cached Unicode text in Draft.h. Native.h moves only native edit painting offscreen so DXUT keeps updating layout. The legacy Essential plugin matched the copy in GTA mafii. Classic approximates its look.
- Composer.h has larger labels and supersampled UI text at ordinary scales. The quick menu opens beneath the gear. Input uses 0xE01C1D21 and tabs use 0xEB141519 with one neutral or channel-colored outline in Frame.h. Version 14 removes the outer shadow and uses 20% opacity for channel borders, preserving the 17% neutral border and active underline. More settings opens the full panel at the right edge with chat at the top left. Only the full panel sets TabScale (90–130%, default 110%). This scales the whole composer independently of the history font.
- Lines defaults to 15 and changes by one from 5 through 30. The renderer caps visible rows to fit. Native /pagesize accepts 10–20 and still controls native scrolling. The time switch looks up the built-in timestamp handler. History.h draws muted HH:MM:SS in PC local time before any badge.
- Enter sends /mo literally. Down then Enter completes /mo to /mods. A second Enter submits the command. Tab or clicking a suggestion adds a trailing space. Arrow keys move the highlight.
- Release Win32 and Channels.cpp passed. The isolated Direct3D preview verified literal /mo and explicit first-choice completion, arrow selection and exact match with a simulated edit box. The preview harness lives in the local obj directory.

- Links.h recognizes ASCII HTTP(S), www and common bare domains in message text. Click a blue URL or its external link icon with chat open to preview the destination and open or copy it. Test multiple links, scrolling and browser focus return in-game. No browser is opened by the tests.
- With input open, right-click a visible line and select Copy chat text to copy sender and text without time, badge or inline colors. Paste via Ctrl+V. Test with scrolled and filtered history and accented names.
- Chat settings keeps the full history and a read-only input preview visible. Controls opens a shortcut guide. The gear shows enabled extras and More channels reveals all optional tabs including Whisper, Live/News, Staff, Announcements, Clan and Marry. SMS includes admin PMs. Faction receives /f /r /d and sends with /f or /r. Old /d and /c defaults fall back to /f. Clan uses bit 256 and always sends with /c. Staff sends with /a or /e. Incoming filters follow the local bugged-samp script. News also stays in Ads for compatibility. All 1,024 visibility masks and representative message formats passed the standalone tests.

### Next in-game checks

1. Test T, F6, slash, Enter, Tab and history recall. Confirm /mo is sent unchanged unless a suggestion is explicitly selected. Reopen SMS and verify drafts and recipients. Check clicks, caret selection and drag at different line counts.
2. Check 5, 15 and 30 lines, wheel and Page Up/Down in full and filtered views. Verify /timestamp and the switch agree across restarts. Confirm client handler compatibility beyond R1.
3. Test More settings with a draft, Esc, camera lock, chat visibility, both languages, narrow windows and 90–130% scaling. Confirm the menu transition does not submit or lose input. Then run the wider validation checklist below.

## Local testing

Close GTA. For a test with Essential, temporarily rename the old root `_chat.asi` to `_chat.asi.disabled` and leave both JSON files intact. Extract Chat.asi and Chat.ini together under modloader/Chat. To revert, move that folder outside modloader and restore the old filename with GTA closed.

Under /mods > Chat > Channels, choose Show tabs for visibility or Reorder / Rename / Filters to edit. The up and down arrows move active tabs by one place. Chat stays first. Changes save automatically.

Press T or F6. Use the gear to choose tabs and set the text size (10-40). Choose the typeface in the gear or under /mods > Chat. Classic is a supersampled Windows Arial Bold approximation. Select a channel to read the matching messages in the native 100-entry history. Chat restores the full feed. The selected tab stays active for the session. Reopening an empty input restores the channel command. With ModManager, use /mods > Chat for the same preferences. SA-MP handles editing, command history and message delivery. Chat draws the message history and input when the client layout is recognized. Chat.log records which display hooks loaded. Selecting a tab with empty input inserts its editable command. A draft takes precedence. Check the command and recipient before pressing Enter. Use Tab to cycle enabled channels or accept a command suggestion. Use the arrow keys to navigate suggestions.

## Validation checklist

- Check placement at 1280x720, 1920x1080 and 2560x1600, including /pagesize, /fontsize, timestamps, F7 and windowed mode.
- Check outgoing and incoming SMS, WT frequency tags, faction colors, clan and VIP ads. Verify the input and recipient stay unchanged when switching tabs.
- Check settings persistence, reconnect, Alt+Tab, menu transitions and input focus. Confirm the prototype stays inactive with _chat.asi.
- Compare frame times with the plugin absent, chat closed, tabs visible and a busy filter open. Repeat on stock R1–R5, DL, Essential and Addon before shipping.

## Implementation notes

The adapter uses SampUtils version detection and the packed CChat layout documented by [SAMP-API](https://github.com/BlastHackNet/SAMP-API/blob/master/src/0.3.7-R1/CChat.h). Enabled chat samples the buffer at most once every 40 ms. The renderer caches glyphs and outlined text geometry. Logging uses received entries without a network hook. Filtering is tuned for the local server formats. Long lines clip at the panel edge and separate continuation entries can miss their channel. The Chat tab restores the full feed. The glyph atlas uses the Windows ANSI code page.
