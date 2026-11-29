#pragma once

#include <Epub/Page.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "activities/Activity.h"
#include "components/OptionPopup.h"
#include "components/themes/BaseTheme.h"
#include "util/WordSelectionInput.h"

class ClipSelectionActivity final : public Activity {
 public:
  enum class Mode : uint8_t { Clip, Lookup, DefinitionLookup };

  struct Selection {
    uint16_t firstPage = 0;
    uint16_t lastPage = 0;
    uint16_t firstWord = 0;
    uint16_t lastWord = 0;
    bool valid = false;
  };

  ClipSelectionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                        std::vector<std::unique_ptr<Page>> pages, int marginLeft, int marginTop, int initialX = -1,
                        int initialY = -1, Mode mode = Mode::Clip);

  // The definition viewer retains these pages until this child exits.
  ClipSelectionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                        std::span<const std::unique_ptr<Page>> borrowedPages, int marginLeft, int marginTop,
                        Selection selection, int initialX = -1, int initialY = -1);

  // Restore a previous selection (page offsets relative to the first page) on enter.
  void setInitialSelection(const Selection& selection) { initialSelection = selection; }

  // Design-correct v3: the selection popup is a single definition card. Its
  // left/main area shows the local-dictionary definition as plain text (not a
  // button, not clickable); a small AI button sits on the right. Lookup is
  // performed automatically once the selection is committed — no button tap.
  // The host injects the lookup capability so this activity stays decoupled
  // from Dictionary; word text in / out is the selected word / its definition.
  using LookupHandler = std::function<bool(const char* word, std::string& definitionOut, std::string& headwordOut)>;
  void setLookupHandler(LookupHandler handler) { lookupHandler_ = std::move(handler); }

  // AI-wire (bit2 batch): the card's AI button fires the real 0x1A scene push
  // via a host-injected closure. `selection` is the full selected passage; the
  // host splits the first-word anchor / ctx and sets PSC_FLAG_EXCERPT itself.
  // Returns frames sent (0 = gated), and reports through `truncatedOut` whether
  // the ctx exceeded PSC_CTX_MAX and was cut (bit0), for the "[CUT]" UI marker.
  using AiSendHandler =
      std::function<int(const char* selection, size_t selectionLen, bool& truncatedOut)>;
  void setAiSendHandler(AiSendHandler handler) { aiSendHandler_ = std::move(handler); }

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool isReaderActivity() const override { return true; }
  bool handleHomeGesture() override;
  // diag-fullspeed: while a 0x07 answer is pending, keep the CPU at full speed
  // (main loop refreshes lastActivityTime + setPowerSaving(false) whenever the
  // foreground activity reports preventAutoSleep). Activity-private, so it can
  // never be cleared by the radio layer's holdsCpu writes, and it releases
  // itself as soon as aiWaiting_ flips false on answer / timeout / exit.
  bool preventAutoSleep() override { return aiWaiting_; }

 private:
  struct WordBox {
    int16_t x = 0;
    int16_t y = 0;
    int16_t width = 0;
    int16_t height = 0;
    uint16_t row = 0;
    uint8_t pageOffset = 0;
    uint16_t pageWordIndex = 0;
    uint32_t startOffset = UINT32_MAX;
    uint32_t endOffset = UINT32_MAX;
    const char* text = nullptr;
    bool paragraphStart = false;
    bool isRtl = false;
    bool discretionaryHyphen = false;
  };

  static constexpr size_t MAX_SELECTABLE_WORDS = 240;

  bool extractWords();
  size_t pageCount() const { return borrowedPages.empty() ? pages.size() : borrowedPages.size(); }
  const Page& pageAt(size_t index) const { return *(borrowedPages.empty() ? pages[index] : borrowedPages[index]); }
  bool isLookup() const { return mode != Mode::Clip; }
  int firstAction() const { return lookupAvailable ? 0 : 1; }
  // Design-final v2: the reader selection bar shows two real actions —
  // dictionary (RPD1 local lookup) and AI (0x1A scene push). DefinitionLookup
  // (re-select inside a definition) keeps a single "dictionary" action.
  int actionCount() const { return mode == Mode::DefinitionLookup ? 1 : 2; }
  int actionAt(int x, int y) const;
  int closestInRow(uint16_t row, int centerX) const;
  int wordAt(int x, int y) const;
  int dragWordAt(int x, int y) const;
  bool selectionContains(int x, int y) const;
  int nextPageStartIndexForTouchDrag() const;
  bool isWithinCurrentPageEndDwellSlop(int x, int y) const;
  void moveVertical(int direction);
  void selectIndex(int index);
  void moveToPage(int pageOffset);
  void confirmSelection(ClippingResult::Action action = ClippingResult::Action::Clip);
  void loopButtons();
  bool handleButtons(uint8_t buttons);
  Rect handleRect(int index, bool start) const;
  Rect actionRect() const;
  int selectionTop() const;
  int textOffset() const;
  int textXOffset() const;
  void cancel();
  bool buildSelectedText(int first, int last, std::string& text) const;
  void drawSelection() const;
  bool renderIncremental();
  void ditherGapBetween(const WordBox& a, const WordBox& b, int offsetX, int offset) const;

  // --- Definition card (design-correct v3) ---
  enum class CardState : uint8_t { Hidden, Looking, Ready, NotFound, Error, AiPending };
  void beginCardLookup();   // extract selected word, kick off lookup (idempotent per selection)
  void runCardLookup();     // perform the (blocking SD) lookup outside the render lock
  void resetCard();          // clear cached definition when the selection changes
  void drawDefinitionCard() const;
  int aiButtonAt(int x, int y) const;  // 0 = AI button hit, -1 = elsewhere
  void openFullDefinition();  // card BODY tap -> full-screen local def (setResult + finish)
  Rect cardRect() const;
  // 000-40a A-3: the definition flattened to one display line (\n/\r -> space,
  // \x01 headword marker dropped). Shared by cardRect() (width measurement) and
  // drawDefinitionCard() (wrapping) so both see the identical string.
  std::string flatDefinition() const;
  Rect cardAiButtonRect(const Rect& card) const;
  Rect cardAiHitRect(const Rect& card) const;  // decoupled 60x55 touch target (visual 45x40)
  void beginAiQuery();      // AI-wire: fire 0x1A via injected handler, enter AiPending
  void pollAiResult();      // AI-wire: consume a fresh 0x07 result or time out back to local def
  void restoreLocalDef();   // AI-wire: fall back to the cached local definition

  std::vector<std::unique_ptr<Page>> pages;
  std::span<const std::unique_ptr<Page>> borrowedPages;
  Selection initialSelection;
  const int marginLeft;
  const int marginTop;
  const int initialX;
  const int initialY;
  const Mode mode;
  bool lookupAvailable = false;
  OptionPopup actionPopup;
  // Design-correct v3 definition card state.
  LookupHandler lookupHandler_;
  AiSendHandler aiSendHandler_;
  CardState cardState_ = CardState::Hidden;
  std::string cardWord_;
  std::string cardDefinition_;
  std::string cardHeadword_;
  bool cardLookupPending_ = false;
  unsigned long aiFeedbackUntil_ = 0;
  // diag-mtu (temporary): short ASCII notice shown in the card text area for a
  // few seconds (e.g. multi-word selection rejected). Empty = no notice.
  std::string cardNotice_;
  // AI-wire batch: keep the local definition so a timeout/failed AI query can
  // always fall back to it (never a blank card).
  std::string cardLocalDefinition_;
  std::string cardLocalHeadword_;
  bool cardHasLocalDef_ = false;
  // 0x07 result consumption: snapshot the last committed generation at query
  // time; a strictly newer generation means pump() decoded a fresh answer.
  // (generation advances only after decode+screen-apply, so no publish/pump race.)
  uint32_t aiWaitBaseGen_ = 0;
  unsigned long aiQueryStartMs_ = 0;
  bool aiWaiting_ = false;
  // bit2 batch: true when this query's 0x1A ctx was cut at PSC_CTX_MAX (bit0
  // set on the wire); carried into AiDefinitionResult for the full-screen "[CUT]".
  bool aiCtxTruncated_ = false;
  // ponytail: retain 16 button frames during refresh; increase only if overflow is observed.
  std::array<uint8_t, 16> pendingButtons{};
  size_t pendingButtonCount = 0;
  WordSelectionInput selectionInput;
  int fontId = 0;
  int lineHeight = 0;
  std::unique_ptr<WordBox[]> words;
  size_t wordCount = 0;
  int selected = 0;
  int rangeStart = -1;
  uint8_t currentPageOffset = 0;
  uint16_t rowCount = 0;
  bool touchDragSelecting = false;
  bool ignoreInitialTouch = false;
  int dragOffsetX = 0;
  int dragOffsetY = 0;
  bool touchDragHasMoved = false;
  int touchDragStartX = 0;
  int touchDragStartY = 0;
  int touchDragPageEndIndex = -1;
  unsigned long touchDragPageEndHeldSince = 0;
  int lastRenderedSelected = -1;
  int lastRenderedRangeStart = -1;
  int lastRenderedPageOffset = -1;
  int lastRenderedTextOffset = 0;
  int lastRenderedTextXOffset = 0;
};
