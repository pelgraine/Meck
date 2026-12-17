# Web Browser & IRC - Meck v1.16

Press **B** from the home screen to open the web browser. It also holds the
**IRC client**.

**Builds that have it:** every T-Deck Pro and T-Deck Max build except the
T-Deck Pro Audio standalone builds, the 40 MHz battery-saver builds and the
repeater builds.

**What it needs:** an SD card, and either WiFi or, on the T-Deck Pro 4G and the
T-Deck Max, the 4G modem with a SIM that has a data allowance.

## Getting Online

If the device already has a connection, the browser opens straight away.
Otherwise, what happens depends on the build:

| Build | What happens |
|-------|--------------|
| T-Deck Pro 4G or T-Deck Max, with Bluetooth | Asks **Browse using 4G data?** Bluetooth stays on if you say yes. If you say no, it warns you that WiFi turns Bluetooth off before it uses WiFi |
| T-Deck Pro 4G or T-Deck Max, without Bluetooth | Tries your saved WiFi network first. If it can't join, it asks **Browse using 4G data?** |
| T-Deck Pro Audio | Joins your saved WiFi network, or opens WiFi setup. On Bluetooth builds this turns Bluetooth off |

The combined Bluetooth + WiFi builds count as having Bluetooth, unless their
WiFi companion connection is on. In that case WiFi is already up, and the
browser uses it.

Answer a question with **Enter** for yes or **Q** for no, or tap **Yes** or
**No**.

### 4G Data

- Meck never uses 4G data without asking. It asks each time you open the
  browser, unless IRC is still connected over 4G.
- The modem has to be on (**Settings > 4G Modem**). If it is off, the browser
  says so and offers WiFi instead. It never turns the modem on by itself.
- An incoming call stops a page or download that is still loading, over 4G or
  WiFi.

### WiFi

The first time you use WiFi, the browser scans and lists up to 10 networks.
Choose one, type its password and press **Enter**. The network is saved to
`/web/wifi.cfg` on the SD card and joined automatically next time.

**WiFi and Bluetooth:** on Bluetooth builds, using WiFi turns Bluetooth off to
free memory, and Bluetooth stays off until you restart the device.

## Browser Home Screen

Use **W / S** to move and **Enter** to select:

| Row | What it does |
|-----|--------------|
| **IRC** | Opens the [IRC client](#irc-client). The row shows your IRC server, or the channel once you are connected |
| **Web** | Type a web address, then press **Enter**. `https://` is added if you leave it out |
| **Search** | Type a search, then press **Enter**. Searches use DuckDuckGo Lite |
| **Bookmarks** | Up to 20 saved pages |
| **History** | The last 30 pages, newest first |

Press **Backspace** on a bookmark to delete it, or **X** to clear cookies and
history. Cookies aren't saved to the SD card, so restarting the device clears
them too.

## Reading Pages

The browser shows the text of a page and leaves out images and layout, so it
suits text-heavy sites best. Links are numbered, for example `[12]`.

**Following a link:** press **L** or **Enter**, type the link's number and press
**Enter**.

**Filling in a form** (a login or search box, for example): press **F**. Use
**W / S** to move between fields and **Enter** to edit a field, tick a box or
press the submit button. If the page has more than one form, **,** and **.**
switch between them. Press **Shift+Backspace** to go back to the page.

**Page limits:** up to 192 KB is downloaded for a page, and up to 96 KB of text
is shown. Anything past that is cut off.

## Downloads

| Link | What is saved |
|------|---------------|
| An `.epub` file | The EPUB |
| An HTML download from Archive of Our Own | The story as a `.txt` file |

Both are saved to the `/books/` folder on the SD card. When a download
finishes, press **Enter** to open the book reader's file list, or **Q** to go
back to the browser. Going to the book reader this way disconnects IRC.

---

## IRC Client

Select the **IRC** row, the first one on the browser home screen. If you aren't connected, the
setup screen opens. If you are, you go straight to the chat.

### IRC Setup

Use **W / S** to move between the fields and **Enter** to edit one. Press
**Enter** again to keep the change.

| Field | Description | Default |
|-------|-------------|---------|
| Server | IRC server address | `irc.eastmesh.au` |
| Port | `6697` connects with TLS encryption. Any other port connects without encryption | 6697 |
| Nick | Your nickname, up to 15 characters | `meck-user` |
| Channel | The channel to join, for example `#meshcore`. You can leave it empty and join one later with `/join` | (none) |
| Connect | Press **Enter** to connect | |

These settings are saved to `/web/irc.cfg` on the SD card when you select
Connect. If your nickname is already in use, Meck changes its last character
and tries again.

### IRC Chat

Press **Enter** to start a message, type it, and press **Enter** again to send
it.

| Command | What it does |
|---------|--------------|
| `/join #channel` | Join a channel |
| `/nick name` | Change your nickname |
| `/me action` | Send an action, such as `/me waves` |
| `/quit` | Disconnect and go back to the browser home screen |

Any other message starting with `/` is sent to the server as a raw IRC command.

The chat keeps the last 64 messages.

**Staying connected:** IRC stays connected while you use the rest of the
browser. If the connection drops, or nothing arrives for 5 minutes, Meck
reconnects after about 10 seconds. While you are outside the browser, on another
Meck screen, IRC isn't checked: new messages wait until you open the browser
again, and it may have to reconnect first.

---

## Key Bindings

### Questions about 4G and WiFi
| Key | Action |
|-----|--------|
| Enter | Yes |
| Q | No |

### WiFi Setup
| Key | Action |
|-----|--------|
| W / S | Move through the networks |
| Enter | Choose a network, connect after typing the password, or scan again after an error |
| Shift+Backspace | Back |

### Browser Home Screen
| Key | Action |
|-----|--------|
| W / S | Move up / down |
| Enter | Open the selected row |
| Backspace | Delete the selected bookmark |
| X | Clear cookies and history |
| Q | Leave the browser |

### Typing an Address or a Search
| Key | Action |
|-----|--------|
| Enter | Go |
| Backspace | Delete the last character |
| Shift+Backspace | Stop typing |

### Reading a Page
| Key | Action |
|-----|--------|
| S / D / Space | Next page |
| W / A | Previous page |
| L or Enter | Follow a link: type its number, then Enter |
| F | Fill in a form |
| B | Back to the last web page you visited |
| K | Bookmark this web page |
| G or Q | Back to the browser home screen |

### Forms
| Key | Action |
|-----|--------|
| W / S | Previous / next field |
| Enter | Edit the field, tick the box or submit. While typing: keep the text and move to the next field |
| , / . | Previous / next form |
| Shift+Backspace | Back to the page. While typing: undo the change |

### IRC Setup
| Key | Action |
|-----|--------|
| W / S | Move between fields |
| Enter | Edit the field, or connect |
| Shift+Backspace | Back to the browser home screen |

### IRC Chat
| Key | Action |
|-----|--------|
| Enter | Start a message / send it |
| Backspace | Delete the last character, or stop writing if the message is empty |
| W / S | Older / newer messages |
| X | Disconnect and go back to the browser home screen |
| Shift+Backspace | Back to the browser home screen and stay connected |

### Touch
| Gesture | Action |
|---------|--------|
| Tap a page | Next page |
| Swipe left / right on a page | Next / previous page |
| Press and hold a page | Back to the last web page you visited |
| Swipe up or down in a list | Move the selection |
| Tap the browser home screen | Open the selected row |
| Press and hold with a bookmark selected | Delete that bookmark |

---

## SD Card Structure

```
/web/
  wifi.cfg         - Saved WiFi network and password
  bookmarks.txt    - One address per line
  history.txt      - Recent addresses, newest first
  irc.cfg          - IRC server, port, nickname and channel
/books/            - Downloaded EPUB and .txt files
```

The WiFi password is stored in `wifi.cfg` as plain text.