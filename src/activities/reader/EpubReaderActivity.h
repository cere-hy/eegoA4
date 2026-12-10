#pragma once

#include <Epub.h>
#include <Epub/FootnoteEntry.h>
#include <Epub/PageLink.h>
#include <Epub/Section.h>

#include <atomic>
#include <memory>
#include <optional>
#include <vector>

#include "ChapterPosition.h"
#include "ClipSelectionActivity.h"
#include "EpubReaderMenuActivity.h"
#include "LinkNoteTitle.h"
#include "ProgressMapper.h"
#include "ReaderActivity.h"
#include "ReaderToolbarUi.h"
#include "components/OptionPopup.h"
#include "util/Dictionary.h"  // design-correct v3: the selection card's local lookup backend

class EpubReaderActivity final : public ReaderActivity {
  std::shared_ptr<Epub> epub;
  // Local RPD1 dictionary shared by the inline definition card. Opened lazily
  // on the first card lookup and reused for the activity's lifetime.
  std::unique_ptr<Dictionary> cardDictionary;
  bool cardDictionaryAttempted = false;
  bool lookupForCard(const char* word, std::string& definitionOut, std::string& headwordOut);
  // AI-wire (bit2): split the selected passage into a first-word anchor + ctx,
  // tag PSC_FLAG_EXCERPT (and PSC_FLAG_CTX_TRUNCATED when cut at 1024 B on a
  // UTF-8 boundary), and fire 0x1A. `truncatedOut` reports bit0 to the card.
  // Returns frames sent (0 = gated); emitScene() logs opcode/payload/frames.
  int sendAiForCard(const char* selection, size_t selectionLen, bool& truncatedOut);
  std::unique_ptr<Epub::SyncMetadata> vocabularyMetadata;
  std::unique_ptr<Section> section = nullptr;
  int currentSpineIndex = 0;
  int nextPageNumber = 0;
  std::optional<uint16_t> pendingPageJump;
  std::string pendingAnchor;
  int cachedSpineIndex = 0;
  int cachedChapterTotalPageCount = 0;
  std::optional<uint32_t> cachedVisibleTextOffset;
  std::optional<uint32_t> currentPageVisibleOffset;
  std::optional<uint32_t> pendingOffsetJump;
  unsigned long lastPageTurnTime = 0UL;
  unsigned long pageTurnDuration = 0UL;
  int8_t pendingManualTurn = 0;
  bool pendingManualTurnTouch = false;
  bool pendingPercentJump = false;
  float pendingSpineProgress = 0.0f;
  bool pendingScreenshot = false;
  bool pendingSyncSaveError = false;
  uint8_t pageLoadRetryCount = 0;
  static constexpr uint8_t MAX_PAGE_LOAD_RETRIES = 3;
  bool automaticPageTurnActive = false;
  bool showDictionaryMessage = false;
  unsigned long dictionaryMessageTime = 0UL;
  bool showFontDamagedMessage = false;
  unsigned long fontDamagedMessageTime = 0UL;
  int idlePrewarmSpine = -1;
  int idlePrewarmPage = -1;
  int idlePrewarmOffset = 0;
  unsigned long lastRenderCompleteMs = 0;
  // 000-49x 41e-1: idle prebuild of the NEXT spine's section cache. One spine only —
  // it starts when the current section is finished and idle, builds a couple of pages
  // per loop tick through the existing background-build yield path, then stops. Any
  // input, build, overlay or heap squeeze cancels it; nothing is retried.
  std::unique_ptr<Section> prebuildSection = nullptr;
  int prebuildSpineIndex = -1;
  unsigned long prebuildStartMs = 0;
  unsigned long prebuildProgressMs = 0;
  uint16_t prebuildLastPageCount = 0;
  // 000-51x 41g-3': the first page presented after the book opens commits
  // straight to Gray3 (no B/W HALF round trip and no invert pair). Consumed by
  // the first renderContents() commit; the panel's own first-refresh safeguard
  // is untouched.
  bool openFramePending = true;
  // 41m: set by the reader-menu result handler when a child screen pops back to
  // the page. The next renderBook() then repaints through the open-frame path
  // (one GC re-pave + the Gray3 commit that rebuilds the history), cleaning the
  // W37 half-saturated white exactly once instead of on every menu repaint.
  bool menuReturnRefreshPending = false;
  // 000-51x 41b-11: rotation position for the banded periodic cleanup.
  uint8_t cleanupBandCursor = 0;
  // True when the refresh counter reached its cleanup point by decrementing,
  // i.e. this is the cadence's own cleanup and may be scoped to one band.
  // Explicit requests (=1 from a manual refresh, the build-popup fallback or a
  // menu return) leave it false and still clean the whole panel.
  bool periodicCleanupPending = false;
  // 000-41a: a page-turn request timestamp used only by the [PAGE] turn wait
  // diagnostic. Set when a manual turn is accepted; consumed once at the next
  // completed render. Zero means no turn is pending measurement.
  unsigned long lastTurnRequestMs = 0;
  // 000-41a-2: entry stamp of renderBook, used only to split the turn wait into
  // recv (input -> renderBook) and build (renderBook -> renderContents) segments.
  // Read-only: no scheduling or buffer behaviour depends on it.
  unsigned long turnBuildStartMs = 0;
  bool recentsEntryRemoved = false;
  bool pendingReadFolderMove = false;

  // Toolbar reader menu (SETTINGS.readerMenuStyle == READER_MENU_TOOLBAR): drawn
  // over the page instead of pushing the full-screen list menu. Select opens the
  // Toolbar; its tools open the Contents/Text/More bottom-sheet panels.
  enum class Overlay { None, Toolbar, Contents, Text, More };
  Overlay overlay = Overlay::None;
  int focusedTool = 0;  // toolbar tool focus: 0=Contents, 1=Text, 2=More
  int panelIndex = 0;   // selected row within the active panel
  // Panel list navigation: a tap steps one row, a hold jumps PANEL_HOLD_STEP rows in one go
  // (a contents list runs to hundreds of chapters). One jump per hold, not a repeat -- every
  // step repaints the panel, so repeating is bounded by the e-ink refresh anyway and reads as
  // sluggish. True once a hold has jumped, so the release that ends it is swallowed.
  static constexpr unsigned long PANEL_HOLD_MS = 1500;
  static constexpr int PANEL_HOLD_STEP = 10;
  bool panelHoldJumped = false;
  // Whether the panel draws its cursor row. Button boards always do; touch
  // boards only once a button has moved it, so a tapped row is not left inverted.
  bool panelCursorShown = false;
  // FreeInkUI chrome + tap targets for the overlay; created when it opens,
  // released when it closes.
  std::unique_ptr<ReaderToolbarUi> toolbarUi;
  // Modal option picker over the panel (same component the Settings screens
  // use), for enum rows: font size / line spacing / alignment / orientation /
  // auto page turn. Toggle rows stay one-tap toggles, as in Settings.
  OptionPopup overlayPopup;
  // True while a clean-page snapshot (renderer.storeBwBuffer) backs the open
  // overlay, letting panel->toolbar steps restore the page without a full
  // re-render. Discarded on close / whenever the page under the overlay changes.
  bool overlayPageStored = false;
  // A background build step lent the framebuffer: it came back white while the panel still shows the
  // page. Until renderBook() redraws, nothing may be painted straight onto it. Set by the loop task,
  // cleared by the render task.
  std::atomic<bool> pageBufferStale{false};
  // True while a deferred overlay chrome refresh (pushOverlayRefresh) may still
  // be running on the panel. settleOverlayRefresh() must run before the
  // framebuffer is touched or another differential refresh is pushed.
  bool overlayRefreshPending = false;
  void pushOverlayRefresh();
  void settleOverlayRefresh();
  int autoTurnOption = 0;  // current auto page-turn rate index (More panel)
  std::vector<EpubReaderMenuActivity::MenuItem> moreItems;
  EpubReaderMenuActivity::MenuAction selectedMenuAction = EpubReaderMenuActivity::MenuAction::SELECT_CHAPTER;

  // Footnote support
  std::vector<FootnoteEntry> currentPageFootnotes;
  std::vector<PageLink> currentPageLinks;
  int currentPageLinkMarginLeft = 0;
  int currentPageLinkMarginTop = 0;
  struct SavedPosition {
    int spineIndex;
    int pageNumber;
  };
  static constexpr int MAX_FOOTNOTE_DEPTH = 3;
  SavedPosition savedPositions[MAX_FOOTNOTE_DEPTH] = {};
  int footnoteDepth = 0;
  // The back-stack outlives the reader (sleep, home) in links.bin so Back
  // still returns to where a followed link was tapped.
  void saveLinkStack() const;
  void loadLinkStack();

  uint16_t buildViewportWidth = 0;
  uint16_t buildViewportHeight = 0;
  bool partialRebuildStartFailed = false;

  int lastSavedSpineIndex = -1;
  int lastSavedPage = -1;
  int lastSavedPageCount = -1;
  // Chapter title shown in the status bar, cached per spine item.
  mutable int statusTitleSpine = -1;
  mutable std::string statusTitle;

  static constexpr int BUILD_PAGES_PER_CHUNK = 8;
  static constexpr int BACKGROUND_BUILD_PAGES_PER_TICK = 2;
  static constexpr size_t BACKGROUND_BUILD_MIN_FREE_HEAP = 32 * 1024;
  static constexpr size_t BACKGROUND_BUILD_MIN_MAX_ALLOC = 16 * 1024;
  // Requires the render lock; heap admission is checked separately by the build tick.
  bool backgroundBuildWanted() const;
  bool buildTickHeapGate();
  bool buildHeapPaused = false;
  // One bounded build step on the loop task, in a frame whose input did nothing. Lays out about
  // BACKGROUND_BUILD_PAGES_PER_TICK pages (one 1 KB parse step may add more) and hands the loop
  // back as soon as a button is down, so a short press is seen before more pages are built.
  // Returns true if a repaint was requested (caller should skip idle prewarm for this frame).
  bool backgroundBuildTick();
  void idlePrewarmTick();
  // 000-49x 41e-1: one bounded step of the next spine's section build, on the same
  // frame-yield path as backgroundBuildTick (no new scheduler). Gated on: current
  // section complete + not building, no overlay, no button/turn pending, heap above
  // the background-build floor, and a post-render settle delay before the first step.
  // Builds only spine currentSpineIndex+1, only when its sections/(n+1).bin is absent,
  // and never chains to n+2. 3 s without a new page abandons it.
  void prebuildNextSpineTick();
  static constexpr uint32_t PREBUILD_IDLE_DELAY_MS = 600;
  static constexpr uint32_t PREBUILD_STALL_MS = 3000;
  bool anyButtonPressed() const;
  // A background build failed in this spine. The error would likely recur, so from then on the
  // spine is built only as far as the reader goes; pages from earlier build steps stay readable.
  int backgroundBuildFailedSpine = -1;
  // Bluetooth page turner: every chapter build stops the radio until the chapter is built and its
  // page is shown. False: the radio still holds or is taking the heap, and the build must not run.
  std::atomic<bool> radioReleasedForBuild{false};
  bool makeRoomForChapterBuild();
  static constexpr uint32_t BUILD_ROOM_WAIT_MS = 5000;
  static constexpr uint32_t BUILD_ROOM_STEP_MS = 50;
  bool inputOverPage() const override { return overlay != Overlay::None || ReaderActivity::inputOverPage(); }
  // "Connecting Bluetooth…" or "Bluetooth failed" in place of the status bar title.
  mutable LinkNoteTitle linkNoteTitle;
  // diag-mtu (temporary): last MTU value painted in the footer. A change in the
  // negotiated MTU triggers one repaint so the ASCII "MTU=xxx" line updates live.
  uint16_t lastShownMtu = 0xFFFF;
  static constexpr size_t RENDER_MIN_FREE_HEAP = 24 * 1024;
  static constexpr int PARTIAL_REBUILD_START_MARGIN = 15;
  static constexpr int BUILD_POPUP_PAGE_THRESHOLD = 20;
  static constexpr size_t BUILD_POPUP_BYTE_THRESHOLD = 96 * 1024;
  static constexpr unsigned long BUILD_POPUP_DEADLINE_MS = 1000;
  bool buildPopupPending = false;
  // S3c: PUSH documents use the dedicated embedded font; every other book keeps
  // the user's global reader font. Centralizes the font-id choice.
  int effectiveReaderFontId() const;
  // b65-s3c-pf4 P1: [ERS] reader-font log is called from 4 hot paths (spec,
  // idle lookahead, page render, contents) — up to ~50 identical lines/620ms.
  // De-dup on the resolved (book, mode, fontId) triple: log only on change.
  struct ReaderFontLogKey {
    bool valid = false;
    std::string book;
    unsigned mode = 0;
    int fontId = 0;
  };
  mutable ReaderFontLogKey lastReaderFontLog_;
  ReaderRenderSpec readerRenderSpecForCurrentBook(uint16_t w, uint16_t h) const;
  void showBuildPopup(GfxRenderer& renderer, int& pagesUntilFullRefresh);
  bool applyDeferredReposition();
  void clearDeferredReposition();
  void rememberCurrentContentOffset();
  bool saveProgress(int spineIndex, int currentPage, int pageCount);
  void jumpToPercent(int percent);
  void onReaderMenuConfirm(EpubReaderMenuActivity::MenuAction action);
  int currentTocIndex() const;
  // Live section position, or the values cached before a child screen
  // released the section.
  ChapterPosition chapterPosition() const;
  int bookPercentFor(const ChapterPosition& position) const;
  void openReaderMenu();
  // Toolbar reader menu (see Overlay above).
  bool usesToolbarMenu() const;
  void openOverlay(Overlay target);
  void closeOverlayToPage();
  void discardOverlayPage();
  void handleOverlayInput();
  void renderOverlay();
  std::string currentChapterTitle() const;
  // Text panel rows (font, size, line spacing, alignment, focus reading).
  std::string textRowName(int row) const;
  std::string textRowValue(int row) const;
  void showTextRowPopup(int row);
  // Persist + re-paginate + re-render under the open panel (live preview).
  void applyTextSettingLive();
  void paintOverlayPopup();
  // Persist the reader text settings, (re)load the selected SD font, and
  // re-paginate the current chapter so changes apply without re-opening the book.
  void applyReaderTextSettings();
  // More panel rows.
  void buildMoreActions();
  std::string moreRowName(int row) const;
  std::string moreRowValue(int row) const;
  void activateMoreRow(int row);
  void openFootnoteSelect(bool reopenMenuOnCancel);
  void openDictionaryWordSelect();
  // Selection to restore when returning from a dictionary lookup.
  ClipSelectionActivity::Selection pendingLookupSelection;
  ClipSelectionActivity::Selection lookupReturnSelection;
  void startClipSelection(int initialX = -1, int initialY = -1,
                          ClipSelectionActivity::Mode mode = ClipSelectionActivity::Mode::Clip);
  bool launchKOReaderSync();
  unsigned long confirmLongPressThreshold() const;
  void toggleAutoPageTurn(uint8_t selectedPageTurnOption);

  void navigateToHref(const std::string& href, bool savePosition = false);
  void restoreSavedPosition();

  void renderContents(std::unique_ptr<Page> page, int orientedMarginTop, int orientedMarginRight,
                      int orientedMarginBottom, int orientedMarginLeft);
  void renderStatusBar() const;
  void applyOrientation(uint8_t orientation);
  void applyInitialOrientation() override;
  // The orientation the current layout was built for. The control center's
  // orientation tile can move SETTINGS.orientation while this reader sits on
  // the activity stack, and Pop restores it without onEnter(), so the drift has
  // to be noticed here rather than assumed away.
  uint8_t appliedOrientation = 0;

  // Modal shown when a protected book refuses to open (loan expired /
  // date unverified); OK exits, "Sync time" (when offered) verifies the
  // clock over Wi-Fi and reopens the book.
  OptionPopup loadFailurePopup;
  // Protection error captured by loadBook() for handleLoadFailure(); the
  // failed Epub itself does not outlive loadBook().
  std::string loadProtectionError;
  // S3cPF8c: embedded-CSS load failure captured by loadBook() and shown once
  // as a non-blocking popup in renderBook(). None = no notice.
  CssLoadGuard::Failure pendingCssNotice = CssLoadGuard::Failure::None;

  bool loadBook() override;
  bool handleLoadFailure() override;
  // Wi-Fi join + SNTP for a loan whose date could not be verified, then a
  // clean re-open of the book.
  void beginLoanTimeSync();
  std::string getBookTitle() const override { return epub ? epub->getTitle() : ""; }
  std::string getBookAuthor() const override { return epub ? epub->getAuthor() : ""; }
  std::string getBookThumbBmpPath() const override { return epub ? epub->getThumbBmpPath() : ""; }
  int getProgressBasisPoints() const override;
  void renderBook() override;
  void onEndOfBookRendered() override;

 public:
  explicit EpubReaderActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string bookPath,
                              bool allowFastInitialRefresh)
      : ReaderActivity("EpubReader", renderer, mappedInput, std::move(bookPath), allowFastInitialRefresh) {}
  ~EpubReaderActivity() override;

  void onEnter() override;   // B4′: register 0x1A scene emitter (radio stays with B3)
  void onExit() override;    // B4′: unregister emitter; NEVER stop advertising
  void loop() override;
  void render(RenderLock&& lock) override;

  bool pageTurn(bool isForward) override;
  bool skipPages(int amount) override;
  bool remoteShortcut(bool readerMenu) override;
  bool isAtEndOfBook() const override;
  void onReturnFromEndOfBook() override;

  bool skipLoopDelay() override;

  ScreenshotInfo getScreenshotInfo() const override;
  CrossPointPosition getCurrentPosition() const;
};
