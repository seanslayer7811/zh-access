# Generals Zero Hour Menu Reader, GPL-2.0-or-later.
#
# Reads the menus of Command & Conquer Generals Zero Hour (Generals Online, the community builds and the
# original game) with the Windows text recognition built into NVDA. It only looks at the screen and moves and
# clicks the mouse like a person would: no game files are changed, nothing is injected into the game and its
# memory is never read, so it works with Generals Online's Easy Anti-Cheat.
#
# Menu mode (on by itself when the main menu is found, or NVDA+Shift+R):
#   Up / Down        previous / next piece of text; the mouse moves onto it
#   Home / End       first / last
#   Enter or Space   click it, then read the screen again
#   Shift+Enter      send Enter to the game (for chat and text boxes)
#   Escape           send Escape to the game, then read the screen again
#   NVDA+Shift+R     read the screen again
#   NVDA+Shift+M     turn menu mode off or on (off: all keys go to the game)
# While menu mode is on the screen is read again every 2 seconds and a new screen is announced.

import api
import appModuleHandler
import core
import keyboardHandler
import mouseHandler
import queueHandler
import tones
import ui
import winUser
from contentRecog import RecogImageInfo, recogUi, uwpOcr
from logHandler import log
from scriptHandler import script

# Words on one OCR line further apart than this many letter heights are separate buttons or labels.
GAP_IN_HEIGHTS = 1.6
POLL_MS = 2000
STARTUP_POLL_MS = 2000
STARTUP_TRIES = 90
# Main menu words of Zero Hour and Generals Online; two of them mean the main menu is up.
MAIN_MENU_WORDS = ("solo play", "multiplayer", "options", "credits", "exit game", "load", "online", "skirmish")

# Keys that belong to menu mode; with menu mode off they go to the game untouched.
MENU_KEYS = {
	"kb:uparrow", "kb:downarrow", "kb:home", "kb:end", "kb:enter", "kb:space", "kb:shift+enter", "kb:escape",
}


class _Recognizer(uwpOcr.UwpOcr):
	def getResizeFactor(self, width, height):
		# Game text is large; half size reads as well and is much quicker on big screens.
		if width >= 2400 or height >= 1400:
			return 0.5
		return super().getResizeFactor(width, height)


class Item:
	__slots__ = ("text", "x", "y", "w", "h")

	def __init__(self, text, x, y, w, h):
		self.text = text
		self.x, self.y, self.w, self.h = x, y, w, h

	@property
	def center(self):
		return (int(self.x + self.w / 2), int(self.y + self.h / 2))


def _itemsFromResult(result):
	"""Split OCR lines into items: runs of words close together on a line, in reading order."""
	info = result.imageInfo
	items = []
	for line in result.data:
		words = [w for w in line if str(w.get("text", "")).strip()]
		if not words:
			continue
		words.sort(key=lambda w: w["x"])
		run = [words[0]]
		for word in words[1:]:
			prev = run[-1]
			gap = word["x"] - (prev["x"] + prev["width"])
			height = max(prev["height"], word["height"], 1)
			if gap > height * GAP_IN_HEIGHTS:
				items.append(_makeItem(run, info))
				run = [word]
			else:
				run.append(word)
		items.append(_makeItem(run, info))
	# Reading order: rows top to bottom, left to right within a row.
	items.sort(key=lambda i: (i.y, i.x))
	ordered = []
	row = []
	for item in items:
		if row and abs((item.y + item.h / 2) - (row[0].y + row[0].h / 2)) > min(item.h, row[0].h) / 2:
			ordered.extend(sorted(row, key=lambda i: i.x))
			row = []
		row.append(item)
	ordered.extend(sorted(row, key=lambda i: i.x))
	return ordered


def _makeItem(words, info):
	text = " ".join(str(w["text"]).strip() for w in words)
	left = min(w["x"] for w in words)
	top = min(w["y"] for w in words)
	right = max(w["x"] + w["width"] for w in words)
	bottom = max(w["y"] + w["height"] for w in words)
	return Item(
		text,
		info.convertXToScreen(left),
		info.convertYToScreen(top),
		info.convertWidthToScreen(right - left),
		info.convertHeightToScreen(bottom - top),
	)


class AppModule(appModuleHandler.AppModule):
	scriptCategory = "Generals Menu Reader"

	def __init__(self, *args, **kwargs):
		super().__init__(*args, **kwargs)
		self.menuMode = False
		self.items = []
		self.index = -1
		self._busy = False
		self._recognizer = None
		self._pollToken = 0
		self._announceNext = False
		self._readyOffered = False
		self._startupTries = 0
		self._startupDone = False
		self._startupScheduled = False

	# ------------------------------------------------------------------ focus and startup

	def isForeground(self):
		obj = api.getForegroundObject()
		return obj is not None and obj.processID == self.processID

	def event_appModule_gainFocus(self):
		if not self._readyOffered:
			self._readyOffered = True
			ui.message("Generals menu reader ready")
		if not self._startupDone:
			self._scheduleStartup()
		elif self.menuMode:
			self._schedulePoll()

	def _scheduleStartup(self):
		if self._startupScheduled:
			return
		self._startupScheduled = True
		core.callLater(STARTUP_POLL_MS, self._startupPoll)

	def event_appModule_loseFocus(self):
		self._cancel()

	def terminate(self):
		self._cancel()
		super().terminate()

	def _startupPoll(self):
		self._startupScheduled = False
		if self._startupDone or not self.isForeground():
			return
		self._startupTries += 1
		if self._startupTries > STARTUP_TRIES:
			self._startupDone = True
			ui.message("Main menu not found. Press NVDA Shift R to read the screen")
			return
		if not self._read(self._onStartupResult):
			self._scheduleStartup()

	def _onStartupResult(self, items):
		if self._startupDone:
			return
		text = " ".join(i.text.lower() for i in (items or []))
		found = [word for word in MAIN_MENU_WORDS if word in text]
		if len(found) >= 2:
			self._startupDone = True
			self._enterMenuMode(items, announce="Main menu")
		else:
			self._scheduleStartup()

	# ------------------------------------------------------------------ recognition

	def _cancel(self):
		if self._recognizer:
			try:
				self._recognizer.cancel()
			except Exception:
				pass
		self._recognizer = None
		self._busy = False

	def _read(self, onItems):
		"""Recognize the game window and call onItems(list of Item) on the main thread."""
		if self._busy or not self.isForeground():
			return False
		obj = api.getForegroundObject()
		try:
			left, top, width, height = obj.location
		except Exception:
			return False
		if width <= 0 or height <= 0:
			return False
		if recogUi._isScreenCurtainActive() and not recogUi._isWgcCaptureSupported():
			ui.message("Text recognition does not work with Screen Curtain on this system")
			return False
		recognizer = _Recognizer()
		try:
			imageInfo = RecogImageInfo.createFromRecognizer(left, top, width, height, recognizer)
			pixels = recogUi._captureImage(imageInfo)
		except Exception:
			log.debugWarning("Generals Menu Reader: capture failed", exc_info=True)
			return False
		self._busy = True
		self._recognizer = recognizer

		def onResult(result):
			# Called on a background thread.
			queueHandler.queueFunction(queueHandler.eventQueue, self._finishRead, recognizer, result, onItems)

		try:
			recognizer.recognize(pixels, imageInfo, onResult)
		except Exception:
			log.debugWarning("Generals Menu Reader: recognition failed to start", exc_info=True)
			self._busy = False
			self._recognizer = None
			return False
		return True

	def _finishRead(self, recognizer, result, onItems):
		if recognizer is not self._recognizer:
			return  # cancelled or replaced
		self._busy = False
		self._recognizer = None
		items = None
		if isinstance(result, Exception):
			log.debugWarning("Generals Menu Reader: recognition failed: %s" % result)
		else:
			try:
				items = _itemsFromResult(result)
			except Exception:
				log.debugWarning("Generals Menu Reader: could not read the result", exc_info=True)
		# None means the reading failed; each caller decides what to do.
		onItems(items)

	# ------------------------------------------------------------------ menu mode

	def _enterMenuMode(self, items, announce=None):
		self.menuMode = True
		self._setItems(items, announce=announce or "Menu")
		self._schedulePoll()

	def _setItems(self, items, announce=None):
		"""Take a new reading; keep the current item if it is still there."""
		old = self.items[self.index] if 0 <= self.index < len(self.items) else None
		self.items = items
		self.index = -1
		if old:
			best = None
			for i, item in enumerate(items):
				if item.text == old.text:
					distance = abs(item.x - old.x) + abs(item.y - old.y)
					if best is None or distance < best[0]:
						best = (distance, i)
			if best:
				self.index = best[1]
		if announce is not None:
			if not items:
				ui.message(announce + ". No text found")
				return
			self.index = 0
			self._moveMouse(items[0])
			ui.message("%s, %d items. %s" % (announce, len(items), items[0].text))

	def _schedulePoll(self, delay=POLL_MS):
		"""(Re)start the polling timer; an older timer still pending is ignored when it fires."""
		if not self.menuMode:
			return
		self._pollToken += 1
		core.callLater(delay, self._poll, self._pollToken)

	def _poll(self, token):
		if token != self._pollToken or not self.menuMode or not self.isForeground():
			return
		if not self._read(self._onPollResult):
			self._schedulePoll()

	def _onPollResult(self, items):
		if not self.menuMode:
			return
		if items is None:
			self._schedulePoll()
			return
		oldTexts = set(i.text for i in self.items)
		newTexts = set(i.text for i in items)
		changed = len(oldTexts ^ newTexts) > max(2, len(oldTexts | newTexts) // 3)
		if changed:
			self._announceNext = False
			self._setItems(items, announce="New screen")
		elif self._announceNext:
			# Same screen after a click: stay on the same item and say it again.
			self._announceNext = False
			self._setItems(items)
			if self.index < 0 and items:
				self.index = 0
			self._speakCurrent()
		else:
			self._setItems(items)
		self._schedulePoll()

	def _rereadSoon(self, delay=1200):
		self._announceNext = True
		self._schedulePoll(delay)

	def _moveMouse(self, item):
		x, y = item.center
		winUser.setCursorPos(x, y)
		# A small move so the game sees the mouse arrive and lights up the button.
		mouseHandler.executeMouseEvent(winUser.MOUSEEVENTF_MOVE, 0, 0)

	def _speakCurrent(self):
		if 0 <= self.index < len(self.items):
			item = self.items[self.index]
			self._moveMouse(item)
			ui.message(item.text)

	# ------------------------------------------------------------------ keys

	def getScript(self, gesture):
		if not self.menuMode and any(i in MENU_KEYS for i in gesture.normalizedIdentifiers):
			return None
		return super().getScript(gesture)

	@script(description="Next text on the screen", gesture="kb:downArrow")
	def script_next(self, gesture):
		if not self.items:
			ui.message("No text found. Press NVDA Shift R")
			return
		if self.index >= len(self.items) - 1:
			tones.beep(220, 40)
			self.index = len(self.items) - 1
		else:
			self.index += 1
		self._speakCurrent()

	@script(description="Previous text on the screen", gesture="kb:upArrow")
	def script_previous(self, gesture):
		if not self.items:
			ui.message("No text found. Press NVDA Shift R")
			return
		if self.index <= 0:
			tones.beep(220, 40)
			self.index = 0
		else:
			self.index -= 1
		self._speakCurrent()

	@script(description="First text on the screen", gesture="kb:home")
	def script_first(self, gesture):
		if self.items:
			self.index = 0
			self._speakCurrent()

	@script(description="Last text on the screen", gesture="kb:end")
	def script_last(self, gesture):
		if self.items:
			self.index = len(self.items) - 1
			self._speakCurrent()

	@script(description="Click the current text, then read the screen again", gestures=["kb:enter", "kb:space"])
	def script_activate(self, gesture):
		if not (0 <= self.index < len(self.items)):
			ui.message("Nothing selected")
			return
		item = self.items[self.index]
		self._moveMouse(item)
		# Give the game a frame or two to see the mouse over the button before clicking.
		core.callLater(80, mouseHandler.executeMouseEvent, winUser.MOUSEEVENTF_LEFTDOWN, 0, 0)
		core.callLater(150, mouseHandler.executeMouseEvent, winUser.MOUSEEVENTF_LEFTUP, 0, 0)
		tones.beep(660, 30)
		self._rereadSoon(1400)

	@script(description="Send Enter to the game", gesture="kb:shift+enter")
	def script_sendEnter(self, gesture):
		keyboardHandler.KeyboardInputGesture.fromName("enter").send()

	@script(description="Send Escape to the game, then read the screen again", gesture="kb:escape")
	def script_escape(self, gesture):
		gesture.send()
		self._rereadSoon(1400)

	@script(description="Read the game screen and use menu mode", gesture="kb:NVDA+shift+r")
	def script_readScreen(self, gesture):
		self._startupDone = True
		ui.message("Reading")

		def done(items):
			if items is None:
				ui.message("Could not read the screen")
				return
			self._enterMenuMode(items, announce="Screen")

		if not self._read(done):
			# A reading is already running; announce the next one.
			self.menuMode = True
			self._rereadSoon(300)

	@script(description="Turn menu mode on or off", gesture="kb:NVDA+shift+m")
	def script_toggleMenuMode(self, gesture):
		self._startupDone = True
		if self.menuMode:
			self.menuMode = False
			self._pollToken += 1
			self._cancel()
			ui.message("Menu mode off, keys go to the game")
		else:
			self.menuMode = True
			ui.message("Menu mode on")
			self._announceNext = False
			self.index = -1
			self._readThenAnnounce()

	def _readThenAnnounce(self):
		def done(items):
			if items is None:
				ui.message("Could not read the screen")
			else:
				self._setItems(items, announce="Screen")
			self._schedulePoll()

		if not self._read(done):
			self._rereadSoon(300)
