#include "ClipSelectionActivity.h"

#include <Arduino.h>
#include <AiResultSink.h>
#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <HalMemory.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <cstring>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "SdCardFontSystem.h"
#include "activities/ActivityResult.h"
#include "clippings/ClippingText.h"
#include "clippings/SelectionGeometry.h"
#include "components/UIScale.h"
#include "components/UITheme.h"
#include "util/DictionaryRegistry.h"
#include "util/WordSelectionInput.h"

using Input = WordSelectionInput;

namespace {

constexpr int TOUCH_DRAG_MOVEMENT_PX = 4;
constexpr unsigned long TOUCH_PAGE_ADVANCE_HOLD_MS = 1000;
constexpr int TOUCH_PAGE_END_DWELL_SLOP_PX = 8;
// Design-final v2: the two selection actions are the local dictionary (RPD1)
// and AI (0x1A). Clip/Bookmark are retired (B2) and kept only to keep indices
// stable for other modes. Slot 0 = Lookup, slot 1 = AiLookup.
constexpr ClippingResult::Action SELECTION_ACTIONS[] = {
    ClippingResult::Action::Lookup, ClippingResult::Action::AiLookup,
    ClippingResult::Action::Clip, ClippingResult::Action::Bookmark};

// Design-correct v3 definition card layout. The card grows upward from the
// selection, keeps the original popup width, shows up to N definition lines in
// the left/main area, and reserves a small AI button on the right. Overflow is
// ellipsised by GfxRenderer::wrappedText (ink-screen: one full refresh total,
// no in-card paging — see RPD1 card design receipt §1).
constexpr int CARD_MAX_DEF_LINES = 4;
// Interaction-final (2026-11-18): AI block is visually enlarged and its touch
// target is DECOUPLED from the drawing rect. Visual = 45x40 (bottom-right, with
// a light-fill + faint border affordance). Hit = 60x55, biased right/down so a
// near-miss never lands in the local-definition full-screen region.
constexpr int CARD_AI_VIS_W = 45;
constexpr int CARD_AI_VIS_H = 40;
constexpr int CARD_AI_HIT_W = 60;
constexpr int CARD_AI_HIT_H = 55;
// The hit rect grows right/down (into card margin, never content) and only
// 5px up/left. 5px <= the 10~15px cap; the small left/up growth stays inside
// the button's own column/gutter, so definition text is never overlapped.
constexpr int CARD_AI_HIT_LEFT_UP = 5;
constexpr unsigned long AI_FEEDBACK_MS = 1200;
// AI-wire: max time the card waits for a 0x07 result before it restores the
// cached local definition. Cloud AI round-trips are typically a few seconds;
// 15 s is a hard ceiling so the card can never hang blank (user requirement).
constexpr unsigned long AI_QUERY_TIMEOUT_MS = 15000UL;

const char* cleanWordStart(const char* text) {
  if (!text) return "";
  if (clippingText::hasEmSpacePrefix(text)) text += 3;
  while (*text != '\0' && (*text == ' ' || *text == '\r' || *text == '\n' || *text == '\t' ||
                           (static_cast<uint8_t>(text[0]) == 0xC2 && static_cast<uint8_t>(text[1]) == 0xA0))) {
    text += static_cast<uint8_t>(text[0]) == 0xC2 ? 2 : 1;
  }
  return text;
}

}  // namespace

ClipSelectionActivity::ClipSelectionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                             std::vector<std::unique_ptr<Page>> pages, const int marginLeft,
                                             const int marginTop, const int initialX, const int initialY,
                                             const Mode mode)
    : Activity("ClipSelection", renderer, mappedInput),
      pages(std::move(pages)),
      marginLeft(marginLeft),
      marginTop(marginTop),
      initialX(initialX),
      initialY(initialY),
      mode(mode) {}

ClipSelectionActivity::ClipSelectionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                             std::span<const std::unique_ptr<Page>> borrowedPages, const int marginLeft,
                                             const int marginTop, const Selection selection, const int initialX,
                                             const int initialY)
    : Activity("ClipSelection", renderer, mappedInput),
      borrowedPages(borrowedPages),
      initialSelection(selection),
      marginLeft(marginLeft),
      marginTop(marginTop),
      initialX(initialX),
      initialY(initialY),
      mode(Mode::DefinitionLookup) {}

void ClipSelectionActivity::onEnter() {
  Activity::onEnter();
  // Design-correct v3: selection commits → an inline definition card appears
  // with the local RPD1 definition in its left/main area (no button tap). A
  // missing/corrupt dict.bin degrades to an in-card "not found" state (never a
  // crash). The legacy action-bar (Lookup/AI) is retained only for the
  // DefinitionLookup re-select mode; the reader selection uses the card.
  lookupAvailable = true;
  resetCard();
  fontId = SETTINGS.getReaderFontId();
  lineHeight = renderer.getLineHeight(fontId);
  const bool extracted = extractWords();
  if (!extracted && mode == Mode::DefinitionLookup) {
    static constexpr StrId OPTIONS[] = {StrId::STR_BACK};
    actionPopup.show(StrId::STR_DICT_LOW_MEMORY, OPTIONS, 1, 0, [this](int) { cancel(); });
    requestUpdate();
    return;
  }
  if (!extracted || wordCount == 0) {
    if (wordCount == 0) LOG_ERR("CLIP", "No selectable words on current page");
    cancel();
    return;
  }
  uint16_t firstPageRows = 0;
  for (size_t i = 0; i < wordCount; ++i) {
    const WordBox& word = words[i];
    if (word.pageOffset != 0) break;
    firstPageRows = std::max<uint16_t>(firstPageRows, static_cast<uint16_t>(word.row + 1));
  }
  const int middle = closestInRow(firstPageRows / 2, renderer.getScreenWidth() / 2);
  if (middle >= 0) selected = middle;
  if (initialSelection.valid) {
    for (size_t i = 0; i < wordCount; ++i) {
      const auto& word = words[i];
      // The definition viewer shows the whole range; otherwise (restoring after a lookup) only place the cursor and
      // leave rangeStart unset so the user can freely pick a new word.
      if (mode == Mode::DefinitionLookup && word.pageOffset == initialSelection.firstPage &&
          word.pageWordIndex == initialSelection.firstWord)
        rangeStart = static_cast<int>(i);
      if (word.pageOffset == initialSelection.lastPage && word.pageWordIndex == initialSelection.lastWord)
        selected = static_cast<int>(i);
    }
  }
  currentPageOffset = words[selected].pageOffset;
  if (initialX >= 0) {
    const int hit = wordAt(initialX, initialY);
    if (hit < 0) {
      cancel();
      return;
    }
    selected = rangeStart = hit;
    ignoreInitialTouch = true;
  }
  requestUpdate();
}

bool ClipSelectionActivity::extractWords() {
  wordCount = 0;
  size_t capacity = 0;
  if (mode == Mode::DefinitionLookup) {
    for (size_t i = 0; i < pageCount(); ++i) {
      for (const auto& element : pageAt(i).elements) {
        if (element->getTag() == TAG_PageLine) {
          const auto* block = static_cast<const PageLine&>(*element).getBlock();
          if (block && block->valid()) capacity += block->wordCount();
        }
      }
    }
    const size_t bytes = capacity * sizeof(WordBox);
    const auto heap = HalMemory::getDefaultHeap();
    if (capacity > UINT16_MAX || heap.largestBlockBytes < bytes || heap.freeBytes < bytes + 8192) {
      LOG_ERR("DICT", "Low heap for selection (%u bytes)", static_cast<unsigned>(bytes));
      return false;
    }
  } else if (pageCount() > 0) {
    size_t firstPageWords = 0;
    for (const auto& element : pageAt(0).elements) {
      if (element->getTag() == TAG_PageLine) {
        const auto* block = static_cast<const PageLine&>(*element).getBlock();
        if (block && block->valid()) firstPageWords += block->wordCount();
      }
    }
    capacity = std::min<size_t>(UINT16_MAX, std::max<size_t>(MAX_SELECTABLE_WORDS, firstPageWords + 10));
  }
  words = makeUniqueNoThrow<WordBox[]>(capacity);
  if (!words) {
    LOG_ERR("CLIP", "OOM: selection words (%u bytes)", static_cast<unsigned>(capacity * sizeof(WordBox)));
    return false;
  }
  rowCount = 0;
  const bool needsFontPrewarm = renderer.isSdCardFont(fontId);
  bool paragraphStartPending = false;

  for (size_t pageOffset = 0; pageOffset < pageCount(); ++pageOffset) {
    uint16_t pageWordIndex = 0;
    for (const auto& element : pageAt(pageOffset).elements) {
      if (element->getTag() != TAG_PageLine) continue;
      const auto& line = static_cast<const PageLine&>(*element);
      const auto& block = line.getBlock();
      if (!block || !block->valid()) continue;

      if (needsFontPrewarm && block->wordCount() != 0) {
        uint8_t styleMask = 0;
        for (uint16_t i = 0; i < block->wordCount(); ++i) {
          styleMask |= static_cast<uint8_t>(1U << (static_cast<uint8_t>(block->wordStyle(i)) & 0x03));
        }
        // Borrow the line's packed words to prepare advances before measuring, without copying or truncating text.
        const char* text = block->wordText(0);
        const uint16_t lastWord = block->wordCount() - 1;
        const size_t textLength = block->wordText(lastWord) + block->wordTextLen(lastWord) + 1 - text;
        renderer.ensureSdCardFontReady(fontId, &text, &textLength, 1, false, false, styleMask);
      }

      const size_t lineStart = wordCount;
      const bool isRtl = block->getBlockStyle().isRtl;
      const int8_t characterSpacing = block->getBlockStyle().characterSpacing;
      const size_t remaining = capacity - lineStart;
      size_t rtlWordCount = 0;
      const int lineFont = TextBlock::renderFontId(renderer, block->blockFontId(fontId), fontId);
      const int rubyShift = block->getRubyShift(renderer.getFontAscenderSize(lineFont));
      for (uint16_t i = 0; i < block->wordCount(); ++i) {
        if (block->wordStartsParagraph(i)) paragraphStartPending = true;
        const char* text = block->wordText(i);
        if (!clippingText::hasVisibleText(text)) continue;

        const auto style = static_cast<EpdFontFamily::Style>(block->wordStyle(i) & ~EpdFontFamily::UNDERLINE);
        const int wordFont = TextBlock::renderFontId(renderer, block->wordFontId(i, fontId), fontId);
        int width = renderer.getTextAdvanceX(wordFont, text, style, characterSpacing);
        if (width <= 0) continue;
        if (i + 1 < block->wordCount() && block->wordXpos(i + 1) > block->wordXpos(i)) {
          width = std::min(width, static_cast<int>(block->wordXpos(i + 1) - block->wordXpos(i)));
        }

        if (!isRtl && wordCount == capacity) break;

        WordBox& word = isRtl ? words[lineStart + (rtlWordCount < remaining ? rtlWordCount : rtlWordCount % remaining)]
                              : words[wordCount++];
        word.x = static_cast<int16_t>(marginLeft + line.xPos + block->wordXpos(i));
        word.y = static_cast<int16_t>(marginTop + line.yPos + rubyShift + block->wordYOffset(renderer, fontId, i));
        word.width = static_cast<int16_t>(width);
        word.height = static_cast<int16_t>(renderer.getLineHeight(wordFont));
        word.row = rowCount;
        word.pageOffset = static_cast<uint8_t>(pageOffset);
        word.pageWordIndex = pageWordIndex++;
        word.startOffset = block->wordSourceRange(i).start;
        word.endOffset = block->wordSourceRange(i).end;
        word.text = text;
        word.paragraphStart = false;
        word.isRtl = isRtl;
        word.discretionaryHyphen = block->wordHasDiscretionaryHyphen(i);
        if (isRtl) ++rtlWordCount;
      }
      if (isRtl) {
        const size_t stored = std::min(remaining, rtlWordCount);
        wordCount = lineStart + stored;
        if (rtlWordCount > remaining) {
          std::rotate(words.get() + lineStart, words.get() + lineStart + rtlWordCount % remaining,
                      words.get() + wordCount);
        }
        std::reverse(words.get() + lineStart, words.get() + wordCount);
      }
      if (wordCount > lineStart && paragraphStartPending) {
        // Whitespace-only tokens are skipped; keep their boundary on the first selectable logical word.
        const auto first =
            std::min_element(words.get() + lineStart, words.get() + wordCount,
                             [](const WordBox& a, const WordBox& b) { return a.startOffset < b.startOffset; });
        first->paragraphStart = true;
        paragraphStartPending = false;
      }
      if (wordCount != lineStart) ++rowCount;
      if (wordCount == capacity) {
        if (mode != Mode::DefinitionLookup) {
          LOG_ERR("CLIP", "Selectable word cap hit (%u); multi-page selection was truncated",
                  static_cast<unsigned>(capacity));
        }
        break;
      }
    }
    if (wordCount == capacity) break;
  }

  return true;
}

int ClipSelectionActivity::closestInRow(const uint16_t row, const int centerX) const {
  int best = -1;
  int bestDistance = INT_MAX;
  for (int i = 0; i < static_cast<int>(wordCount); ++i) {
    if (words[i].row != row) continue;
    const int distance = std::abs(words[i].x + words[i].width / 2 - centerX);
    if (distance < bestDistance) {
      bestDistance = distance;
      best = i;
    }
  }
  return best;
}

int ClipSelectionActivity::wordAt(const int x, int y) const {
  y -= textOffset();
  constexpr int SLOP = 4;
  for (int i = 0; i < static_cast<int>(wordCount); ++i) {
    const WordBox& word = words[i];
    if (word.pageOffset != currentPageOffset) continue;
    if (x >= word.x - SLOP && x < word.x + word.width + SLOP && y >= word.y - SLOP && y < word.y + word.height + SLOP) {
      return i;
    }
  }
  return -1;
}

int ClipSelectionActivity::dragWordAt(const int x, int y) const {
  y -= textOffset();
  int best = -1;
  Rect nearest{};
  for (int i = 0; i < static_cast<int>(wordCount); ++i) {
    const WordBox& word = words[i];
    if (word.pageOffset != currentPageOffset) continue;
    const Rect candidate{word.x, word.y, word.width, word.height};
    if (best < 0 || selectionGeometry::nearerWord(candidate, nearest, x, y)) {
      nearest = candidate;
      best = i;
    }
  }
  return best;
}

bool ClipSelectionActivity::selectionContains(const int x, const int y) const {
  const int offset = textOffset();
  const WordBox* previous = nullptr;
  for (int i = std::min(rangeStart, selected); i <= std::max(rangeStart, selected); ++i) {
    const WordBox& word = words[i];
    if (word.pageOffset != currentPageOffset) continue;
    int left = word.x;
    int right = word.x + word.width;
    if (previous && previous->row == word.row) {
      left = std::min(left, static_cast<int>(previous->x));
      right = std::max(right, previous->x + previous->width);
    }
    if (selectionGeometry::contains(Rect{left, word.y + offset, right - left, word.height}, x, y)) return true;
    previous = &word;
  }
  return false;
}

int ClipSelectionActivity::nextPageStartIndexForTouchDrag() const {
  if (!touchDragHasMoved || rangeStart < 0 || selected < rangeStart) return -1;

  const uint8_t currentPage = words[selected].pageOffset;
  for (int i = selected + 1; i < static_cast<int>(wordCount); ++i) {
    if (words[i].pageOffset > currentPage) return i;
  }
  return -1;
}

bool ClipSelectionActivity::isWithinCurrentPageEndDwellSlop(const int x, const int y) const {
  if (selected < 0 || selected >= static_cast<int>(wordCount)) return false;
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  if (selectionGeometry::atBottomEdge(safe, lineHeight, x, y)) return true;
  if (selected + 1 < static_cast<int>(wordCount) && words[selected + 1].pageOffset == currentPageOffset) return false;
  const WordBox& word = words[selected];
  const int wordY = word.y + textOffset();
  return word.pageOffset == currentPageOffset && x >= word.x - TOUCH_PAGE_END_DWELL_SLOP_PX &&
         x < word.x + word.width + TOUCH_PAGE_END_DWELL_SLOP_PX && y >= wordY - TOUCH_PAGE_END_DWELL_SLOP_PX &&
         y < wordY + word.height + TOUCH_PAGE_END_DWELL_SLOP_PX;
}

void ClipSelectionActivity::moveVertical(const int direction) {
  const int targetRow = static_cast<int>(words[selected].row) + direction;
  if (targetRow < 0 || targetRow >= rowCount) return;
  const int next = closestInRow(static_cast<uint16_t>(targetRow), words[selected].x + words[selected].width / 2);
  if (next >= 0 && next != selected) {
    selectIndex(next);
  }
}

void ClipSelectionActivity::selectIndex(const int index) {
  if (index < 0 || index >= static_cast<int>(wordCount) || index == selected) return;
  selected = index;
  currentPageOffset = words[selected].pageOffset;
  resetCard();  // selection changed — drop any cached definition
  requestUpdate();
}

void ClipSelectionActivity::moveToPage(const int pageOffset) {
  if (pageOffset < 0 || pageOffset >= static_cast<int>(pageCount()) || pageOffset == currentPageOffset) return;
  for (int i = 0; i < static_cast<int>(wordCount); ++i) {
    if (words[i].pageOffset == pageOffset) {
      selectIndex(i);
      return;
    }
  }
}

bool ClipSelectionActivity::buildSelectedText(const int first, const int last, std::string& text) const {
  text.clear();
  text.reserve(CLIPPING_TEXT_MAX);
  const size_t count = last - first + 1;
  auto order = makeUniqueNoThrow<uint16_t[]>(count);
  if (!order) {
    LOG_ERR("CLIP", "OOM: selection export order");
    return false;
  }
  bool allSourcesKnown = true;
  for (size_t i = 0; i < count; ++i) {
    order[i] = static_cast<uint16_t>(first + i);
    allSourcesKnown &= words[order[i]].startOffset != UINT32_MAX && words[order[i]].endOffset != UINT32_MAX;
  }
  // Keep navigation in visual order and export in logical source order.
  if (allSourcesKnown) {
    std::sort(order.get(), order.get() + count, [this](const uint16_t a, const uint16_t b) {
      if (words[a].startOffset == words[b].startOffset) return a < b;
      return words[a].startOffset < words[b].startOffset;
    });
  }
  for (size_t i = 0; i < count; ++i) {
    const WordBox& current = words[order[i]];
    const char* word = cleanWordStart(current.text);
    char separator = '\0';
    if (i > 0) {
      const WordBox& previous = words[order[i - 1]];
      const bool sourceKnown = previous.endOffset != UINT32_MAX && current.startOffset != UINT32_MAX;
      const bool separated = sourceKnown ? current.startOffset > previous.endOffset
                                         : current.row != previous.row || current.x > previous.x + previous.width + 2;
      if (current.paragraphStart) {
        separator = '\n';
      } else if (separated) {
        separator = ' ';
      }
    }
    if (!clippingText::append(text, word, separator, CLIPPING_TEXT_MAX, current.discretionaryHyphen)) {
      return false;
    }
  }
  return true;
}

void ClipSelectionActivity::confirmSelection(const ClippingResult::Action action) {
  if (rangeStart < 0) {
    rangeStart = selected;
    requestUpdate();
    return;
  }

  const int first = std::min(rangeStart, selected);
  const int last = std::max(rangeStart, selected);
  ClippingResult result;
  result.action = action;
  const auto heap = HalMemory::getDefaultHeap();
  // reserve() aborts on OOM; leave room for the sort order and error popup too.
  const size_t requiredHeap = CLIPPING_TEXT_MAX + 1 + (last - first + 1) * sizeof(uint16_t) + 1024;
  const bool lowMemory = heap.largestBlockBytes < CLIPPING_TEXT_MAX + 1 || heap.freeBytes < requiredHeap;
  if (lowMemory || !buildSelectedText(first, last, result.text)) {
    static constexpr StrId OPTIONS[] = {StrId::STR_BACK};
    actionPopup.show(StrId::STR_MEMORY_ERROR, OPTIONS, 1, 0, [](int) {});
    requestUpdate();
    return;
  }
  result.startPageOffset = words[first].pageOffset;
  result.endPageOffset = words[last].pageOffset;
  result.startWordIndex = words[first].pageWordIndex;
  result.endWordIndex = words[last].pageWordIndex;
  result.wordCount = static_cast<uint16_t>(last - first + 1);
  result.cursorAtStart = selected < rangeStart;
  result.startOffset = UINT32_MAX;
  result.endOffset = 0;
  for (int i = first; i <= last; ++i) {
    if (words[i].startOffset == UINT32_MAX || words[i].endOffset == UINT32_MAX) {
      result.startOffset = result.endOffset = UINT32_MAX;
      break;
    }
    result.startOffset = std::min(result.startOffset, words[i].startOffset);
    result.endOffset = std::max(result.endOffset, words[i].endOffset);
  }
  setResult(std::move(result));
  finish();
}

void ClipSelectionActivity::cancel() {
  // S0 (b65): freeze the sink's current generation as a sticky discard floor
  // BEFORE finishing. cancel() destroys this Activity; a re-tap creates a new
  // instance whose aiWaitBaseGen_ is freshly snapshotted. Any reply to the
  // query being cancelled that lands around that snapshot could otherwise
  // satisfy `gen > baseGen` and be mis-attributed. The floor lives in the sink
  // (global) so it survives across Activity instances; invalidateUpTo() also
  // clears a half-reassembled 0x08. pollAiResult rejects gen <= floor.
  aireceivesink::invalidateUpTo(aireceivesink::currentGeneration());
  LOG_INF("AI", "card AI cancel: discardFloor=%u + seg reset",
          (unsigned)aireceivesink::discardFloor());
  resetCard();
  ActivityResult result;
  result.isCancelled = true;
  setResult(std::move(result));
  finish();
}

bool ClipSelectionActivity::handleHomeGesture() {
  cancel();
  return true;
}

void ClipSelectionActivity::loopButtons() {
  const uint8_t buttons = selectionInput.pollButtons(mappedInput, millis());
  if (buttons) {
    if (pendingButtonCount < pendingButtons.size()) {
      pendingButtons[pendingButtonCount++] = buttons;
    } else {
      LOG_ERR("CLIP", "Selection button queue full");
    }
  }

  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) return;
  size_t processed = 0;
  while (processed < pendingButtonCount) {
    if (handleButtons(pendingButtons[processed++])) break;
  }
  std::move(pendingButtons.begin() + processed, pendingButtons.begin() + pendingButtonCount, pendingButtons.begin());
  pendingButtonCount -= processed;
}

void ClipSelectionActivity::loop() {
  // Design-correct v3: perform the blocking SD lookup outside any render lock,
  // mirroring DictionaryWordSelectActivity::performLookup(). The "Looking…"
  // card was painted by the requestUpdate() in beginCardLookup().
  if (cardLookupPending_) {
    runCardLookup();
    return;
  }
  // diag-mtu (temporary): clear an expired rejection notice and repaint once so
  // the card returns to its real state (local definition / not-found).
  if (!cardNotice_.empty() && millis() >= aiFeedbackUntil_) {
    cardNotice_.clear();
    requestUpdate();
  }
  // AI-wire: while waiting for the 0x07 answer, poll the receive sink on the
  // main loop (no render lock). main.cpp already calls aireceivesink::pump()
  // every iteration; here we only read the decoded result / enforce timeout.
  if (aiWaiting_) {
    // Interaction-final: BACK cancels the in-flight AI wait and returns to the
    // reader immediately — no blind 15 s timeout. loopButtons() below is skipped
    // while waiting, so poll the edges here; on BACK, finish with isCancelled.
    const uint8_t waitButtons = selectionInput.pollButtons(mappedInput, millis());
    if (waitButtons & Input::INPUT_BACK) {
      LOG_INF("AI", "card AI wait CANCELLED by BACK after %lums", millis() - aiQueryStartMs_);
      cancel();  // resetCard() clears aiWaiting_; isCancelled result -> reader page
      return;
    }
    pollAiResult();
    return;
  }
  if (wordCount == 0 && !actionPopup.isActive()) {
    cancel();
    return;
  }
  if (!mappedInput.hasTouch()) {
    loopButtons();
    return;
  }

  RenderLock lock;
  if (actionPopup.handleInput(mappedInput, [this] { requestUpdate(); })) return;

  int touchX = 0;
  int touchY = 0;
  if (ignoreInitialTouch) {
    if (!mappedInput.isScreenTouchHeld(touchX, touchY)) {
      ignoreInitialTouch = false;
      // Long-press entry: the user has now released. Selection was already
      // committed in onEnter, so auto-populate the card here (no button tap).
      if (rangeStart >= 0 && mode != Mode::DefinitionLookup && lookupHandler_)
        beginCardLookup();
      else
        requestUpdate();
    }
    return;
  }
  if (!touchDragSelecting && mappedInput.wasScreenTapped(touchX, touchY)) {
    if (rangeStart >= 0) {
      // Definition card hit regions are mutually exclusive, checked in order:
      //   1) right AI button -> fire 0x1A scene push, wait for 0x07 (never opens the page);
      //   2) card body (text area, AI button excluded) -> full-screen local def page;
      //   3) outside the card -> falls through to the selection/cancel handling below.
      // The AI button is tested first, so a single tap can never trigger two actions.
      if (cardState_ != CardState::Hidden) {
        if (aiButtonAt(touchX, touchY) == 0) {
          beginAiQuery();
          return;
        }
        if (selectionGeometry::contains(cardRect(), touchX, touchY)) {
          // Only a Ready card has a full local definition worth showing. While
          // Looking/AiPending/NotFound/Error, keep the body inert (no jump).
          if (cardState_ == CardState::Ready && cardHasLocalDef_) openFullDefinition();
          return;  // consumed by the card in all states — never falls through to cancel()
        }
      } else {
        // Legacy action bar (DefinitionLookup re-select mode) — unchanged.
        const int action = actionAt(touchX, touchY);
        if (action >= 0) {
          confirmSelection(SELECTION_ACTIONS[firstAction() + action]);
          return;
        }
      }
      const int first = std::min(rangeStart, selected);
      const int last = std::max(rangeStart, selected);
      const bool onStart = words[first].pageOffset == currentPageOffset &&
                           selectionGeometry::contains(handleRect(first, true), touchX, touchY);
      const bool onEnd = words[last].pageOffset == currentPageOffset &&
                         selectionGeometry::contains(handleRect(last, false), touchX, touchY);
      if (!onStart && !onEnd && !selectionContains(touchX, touchY)) cancel();
    } else {
      const int hit = wordAt(touchX, touchY);
      if (hit < 0) {
        cancel();
      } else {
        selected = rangeStart = hit;
        if (mode != Mode::DefinitionLookup && lookupHandler_) beginCardLookup();
        else requestUpdate();
      }
    }
    return;
  }
  if (touchDragSelecting) {
    if (mappedInput.isScreenTouchHeld(touchX, touchY)) {
      const int deltaX = touchX - touchDragStartX;
      const int deltaY = touchY - touchDragStartY;
      touchDragHasMoved = touchDragHasMoved || deltaX >= TOUCH_DRAG_MOVEMENT_PX || deltaX <= -TOUCH_DRAG_MOVEMENT_PX ||
                          deltaY >= TOUCH_DRAG_MOVEMENT_PX || deltaY <= -TOUCH_DRAG_MOVEMENT_PX;

      const int hit = dragWordAt(touchX + dragOffsetX, touchY + dragOffsetY);
      if (hit >= 0) {
        selectIndex(hit);
      }

      // Hold at the bottom edge or on the final word to extend onto the next page.
      const int nextPageStart = nextPageStartIndexForTouchDrag();
      if (nextPageStart >= 0 && (isWithinCurrentPageEndDwellSlop(touchX, touchY) ||
                                 isWithinCurrentPageEndDwellSlop(touchX + dragOffsetX, touchY + dragOffsetY))) {
        const unsigned long now = millis();
        if (touchDragPageEndIndex != nextPageStart) {
          touchDragPageEndIndex = nextPageStart;
          touchDragPageEndHeldSince = now;
        } else if (now - touchDragPageEndHeldSince >= TOUCH_PAGE_ADVANCE_HOLD_MS) {
          touchDragPageEndIndex = -1;
          selectIndex(nextPageStart);
          dragOffsetX = dragOffsetY = 0;
        }
      } else {
        touchDragPageEndIndex = -1;
      }
      return;
    }
    touchDragSelecting = false;
    touchDragHasMoved = false;
    touchDragPageEndIndex = -1;
    // Selection committed on release → auto-populate the definition card
    // (no button tap). Applies to reader selection modes; DefinitionLookup
    // keeps its legacy re-select action bar for chained lookups.
    if (rangeStart >= 0 && mode != Mode::DefinitionLookup && lookupHandler_) beginCardLookup();
    else requestUpdate();
    return;
  } else if (mappedInput.wasScreenTouchPressed(touchX, touchY)) {
    if (rangeStart >= 0) {
      if (actionAt(touchX, touchY) >= 0) return;
      const int first = std::min(rangeStart, selected);
      const int last = std::max(rangeStart, selected);
      for (int endpoint = 0; endpoint < 2; ++endpoint) {
        const int index = endpoint == 0 ? first : last;
        if (words[index].pageOffset != currentPageOffset) continue;
        const Rect handle = handleRect(index, endpoint == 0);
        if (touchX < handle.x || touchX >= handle.x + handle.width || touchY < handle.y ||
            touchY >= handle.y + handle.height)
          continue;
        selected = index;
        rangeStart = endpoint == 0 ? last : first;
        dragOffsetX = words[index].x + words[index].width / 2 - touchX;
        dragOffsetY = words[index].y + textOffset() + words[index].height / 2 - touchY;
        touchDragSelecting = true;
        touchDragHasMoved = false;
        touchDragStartX = touchX;
        touchDragStartY = touchY;
        touchDragPageEndIndex = -1;
        return;
      }
      return;
    }
    const int hit = wordAt(touchX, touchY);
    if (hit >= 0) {
      selected = rangeStart = hit;
      dragOffsetX = 0;
      dragOffsetY = 0;
      touchDragSelecting = true;
      touchDragHasMoved = false;
      touchDragStartX = touchX;
      touchDragStartY = touchY;
      touchDragPageEndIndex = -1;
      requestUpdate();
    }
    return;
  }

  const uint8_t buttons = Input::buttonEdges(mappedInput);
  if (buttons & (Input::INPUT_BACK | Input::INPUT_CONFIRM)) {
    handleButtons(buttons);
    return;
  }

  const auto swipe = mappedInput.wasSwipe();
  if (swipe == MappedInputManager::SwipeDir::Left || swipe == MappedInputManager::SwipeDir::Up) {
    moveToPage(static_cast<int>(currentPageOffset) + 1);
    return;
  }
  if (swipe == MappedInputManager::SwipeDir::Right || swipe == MappedInputManager::SwipeDir::Down) {
    moveToPage(static_cast<int>(currentPageOffset) - 1);
    return;
  }

  handleButtons(buttons);
}

bool ClipSelectionActivity::handleButtons(const uint8_t buttons) {
  if (actionPopup.handleButtons(buttons & Input::INPUT_PREVIOUS, buttons & Input::INPUT_NEXT,
                                buttons & Input::INPUT_CONFIRM, buttons & Input::INPUT_BACK,
                                [this] { requestUpdate(); }))
    return true;

  if (buttons & Input::INPUT_BACK) {
    if (rangeStart >= 0 && mode != Mode::DefinitionLookup) {
      rangeStart = -1;
      requestUpdate();
    } else {
      cancel();
    }
    return true;
  }

  if (buttons & Input::INPUT_CONFIRM) {
    // Design-correct v3: for reader selection modes, confirm commits the
    // selection and shows the definition card instead of finishing. The
    // DefinitionLookup chain keeps the legacy confirm-to-result behaviour.
    if (rangeStart < 0) {
      rangeStart = selected;
      requestUpdate();
    } else if (mode != Mode::DefinitionLookup && lookupHandler_) {
      beginCardLookup();
    } else {
      confirmSelection(isLookup() ? ClippingResult::Action::Lookup : ClippingResult::Action::Clip);
    }
    return true;
  }

  const int next =
      selectionGeometry::horizontalIndex(selected, static_cast<int>(wordCount), buttons & Input::INPUT_LEFT,
                                         buttons & Input::INPUT_RIGHT, words[selected].isRtl);
  if (next != selected) {
    selectIndex(next);
  } else if (buttons & Input::INPUT_UP) {
    moveVertical(-1);
  } else if (buttons & Input::INPUT_DOWN) {
    moveVertical(1);
  }
  return false;
}

Rect ClipSelectionActivity::handleRect(const int index, const bool start) const {
  const WordBox& word = words[index];
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const int size = std::max(24, UITheme::getInstance().getMetrics().verticalSpacing * 2);
  const bool left = start != word.isRtl;
  const int edge = left ? word.x : word.x + word.width;
  return Rect{std::clamp(edge - (left ? size : 0), safe.x, safe.x + safe.width - size),
              std::clamp(word.y + textOffset() + word.height, safe.y, safe.y + safe.height - size), size, size};
}

int ClipSelectionActivity::selectionTop() const {
  const int first = std::min(rangeStart, selected);
  const int last = std::max(rangeStart, selected);
  int top = renderer.getScreenHeight();
  for (int i = first; i <= last; ++i) {
    if (words[i].pageOffset == currentPageOffset) top = std::min(top, static_cast<int>(words[i].y));
  }
  return top;
}

int ClipSelectionActivity::actionAt(const int x, const int y) const {
  return selectionGeometry::actionAt(actionRect(), UITheme::getInstance().getMetrics().menuSpacing, x, y,
                                     actionCount());
}

Rect ClipSelectionActivity::actionRect() const {
  Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const auto& metrics = UITheme::getInstance().getMetrics();
  int top, right, bottom, left;
  renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  const int rightEdge = std::min(safe.x + safe.width, renderer.getScreenWidth() - right);
  const int bottomEdge = std::min(safe.y + safe.height, renderer.getScreenHeight() - bottom);
  safe.x = std::max(safe.x, left);
  safe.y = std::max(safe.y, top) + std::max(metrics.topPadding, metrics.verticalSpacing);
  safe.width = rightEdge - safe.x;
  safe.height = bottomEdge - safe.y;
  const int font = uiScaleSpec().smallFontId;
  const int labelWidth = renderer.getTextWidth(font, tr(STR_LOOKUP));
  const int padding = metrics.menuSpacing;
  const int count = actionCount();
  const int width = std::min(safe.width, count * (labelWidth + padding * 2) + padding * (count + 1));
  const int lines = labelWidth > (width - padding * (count + 1)) / count ? 2 : 1;
  const int height = std::max(36, renderer.getLineHeight(font) * lines + padding * 2);
  int first = std::min(rangeStart, selected);
  const int last = std::max(rangeStart, selected);
  while (first < last && words[first].pageOffset < currentPageOffset) ++first;
  return selectionGeometry::actions(safe, selectionTop(), height + padding * 2, metrics.verticalSpacing, width,
                                    words[first].x - padding);
}

int ClipSelectionActivity::textOffset() const {
  if (!mappedInput.hasTouch() && wordCount) {
    const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
    const WordBox& cursor = words[selected];
    return selectionGeometry::keepVisible(cursor.y, cursor.height, safe.y, safe.height);
  }
  return 0;
}

int ClipSelectionActivity::textXOffset() const {
  if (mappedInput.hasTouch() || !wordCount) return 0;
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const WordBox& cursor = words[selected];
  return selectionGeometry::keepVisible(cursor.x, cursor.width, safe.x, safe.width);
}

void ClipSelectionActivity::ditherGapBetween(const WordBox& a, const WordBox& b, const int offsetX,
                                             const int offset) const {
  if (a.row != b.row || a.pageOffset != b.pageOffset) return;
  const int leftRight = std::min(a.x + a.width, b.x + b.width);
  const int rightLeft = std::max(a.x, b.x);
  if (leftRight < rightLeft) {
    renderer.fillRectDither(leftRight + offsetX, a.y + offset, rightLeft - leftRight, a.height, Color::LightGray,
                            GfxRenderer::DitherMode::PreserveInk);
  }
}

bool ClipSelectionActivity::renderIncremental() {
  // The definition card spans beyond the word clip rect; any card state must
  // take the full-render path so the card is painted/cleared completely.
  if (cardState_ != CardState::Hidden) return false;
  if (actionPopup.isActive() || mappedInput.hasTouch()) return false;
  if (lastRenderedPageOffset < 0 || lastRenderedPageOffset != currentPageOffset) return false;
  const int offset = textOffset();
  const int offsetX = textXOffset();
  if (offset != lastRenderedTextOffset || offsetX != lastRenderedTextXOffset) return false;
  if (lastRenderedSelected < 0 || lastRenderedSelected >= static_cast<int>(wordCount)) return false;
  if (selected < 0 || selected >= static_cast<int>(wordCount)) return false;
  const bool startingRange = lastRenderedRangeStart < 0 && rangeStart == selected && selected == lastRenderedSelected;
  if (rangeStart != lastRenderedRangeStart && !startingRange) return false;
  if (selected == lastRenderedSelected && rangeStart == lastRenderedRangeStart) return true;

  const int firstOld =
      lastRenderedRangeStart < 0 ? lastRenderedSelected : std::min(lastRenderedRangeStart, lastRenderedSelected);
  const int lastOld =
      lastRenderedRangeStart < 0 ? lastRenderedSelected : std::max(lastRenderedRangeStart, lastRenderedSelected);
  const int firstNew = rangeStart < 0 ? selected : std::min(rangeStart, selected);
  const int lastNew = rangeStart < 0 ? selected : std::max(rangeStart, selected);
  if (words[firstOld].pageOffset != currentPageOffset || words[lastOld].pageOffset != currentPageOffset ||
      words[firstNew].pageOffset != currentPageOffset || words[lastNew].pageOffset != currentPageOffset)
    return false;

  const auto& page = pageAt(currentPageOffset);
  // Cached images bypass the logical clip; their polarity restoration needs a full repaint.
  if (selected != lastRenderedSelected && page.hasImages()) return false;
  int left = INT_MAX, top = INT_MAX, right = INT_MIN, bottom = INT_MIN;
  if (selected != lastRenderedSelected) {
    for (int i = 0; i < static_cast<int>(wordCount); ++i) {
      const auto& word = words[i];
      if (word.pageOffset != currentPageOffset) continue;
      const bool wasSelected = i >= firstOld && i <= lastOld;
      const bool isSelected = i >= firstNew && i <= lastNew;
      if (i != selected && i != lastRenderedSelected && wasSelected == isSelected) continue;
      // Include the adjacent gaps; shrinking a range must remove their highlight too.
      for (int j = std::max(0, i - 1); j <= std::min(static_cast<int>(wordCount) - 1, i + 1); ++j) {
        const auto& neighbor = words[j];
        if (neighbor.pageOffset != currentPageOffset || neighbor.row != word.row) continue;
        left = std::min(left, neighbor.x + offsetX);
        top = std::min(top, neighbor.y + offset);
        right = std::max(right, neighbor.x + offsetX + neighbor.width);
        bottom = std::max(bottom, neighbor.y + offset + neighbor.height);
      }
    }
  }
  const auto clip = renderer.getClipRect();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  left = std::max({left, clip[0], safe.x});
  top = std::max({top, clip[1], safe.y});
  right = std::min({right, clip[0] + clip[2], safe.x + safe.width});
  bottom = std::min({bottom, clip[1] + clip[3], safe.y + safe.height});
  if (left < right && top < bottom) {
    renderer.setClipRect(left, top, right - left, bottom - top);
    auto scope = renderer.getFontCacheManager()->createPrewarmScope();
    page.render(renderer, fontId, marginLeft + offsetX, marginTop + offset);
    scope.endScanAndPrewarm();
    renderer.fillRect(left, top, right - left, bottom - top, false);
    page.render(renderer, fontId, marginLeft + offsetX, marginTop + offset);
    drawSelection();
    renderer.setClipRect(clip[0], clip[1], clip[2], clip[3]);
  }
  const auto labels = mappedInput.mapLabels(
      tr(STR_BACK), rangeStart < 0 ? tr(STR_SELECT) : (isLookup() ? tr(STR_LOOKUP) : tr(STR_DONE)), tr(STR_DIR_LEFT),
      tr(STR_DIR_RIGHT));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
  lastRenderedSelected = selected;
  lastRenderedRangeStart = rangeStart;
  return true;
}

// --- Design-correct v3 definition card ------------------------------------

void ClipSelectionActivity::resetCard() {
  cardState_ = CardState::Hidden;
  cardWord_.clear();
  cardDefinition_.clear();
  cardHeadword_.clear();
  cardLookupPending_ = false;
  cardLocalDefinition_.clear();
  cardLocalHeadword_.clear();
  cardHasLocalDef_ = false;
  aiWaiting_ = false;
  cardNotice_.clear();
}

void ClipSelectionActivity::beginCardLookup() {
  if (cardLookupPending_) return;
  int first = std::min(rangeStart, selected);
  int last = std::max(rangeStart, selected);
  // 000-40c: a discretionary-hyphen word is stored as two WordBoxes ("dis-" +
  // "content") because the layout splits it at a line end. Looking up either
  // fragment alone can never hit a headword. Join the two halves when the
  // source ranges are exactly adjacent — the layout drops the synthetic '-'
  // from the prefix's source range (ParsedText.cpp:1930), so equality of
  // endOffset/startOffset means "same source word, split by hyphenation".
  // Multi-word drag selections (first != last) are left untouched so a phrase
  // can never be glued at its edges.
  if (first == last && selected >= 0 && static_cast<size_t>(selected) < wordCount) {
    const WordBox& head = words[selected];
    if (head.discretionaryHyphen && static_cast<size_t>(selected) + 1 < wordCount &&
        head.endOffset != UINT32_MAX && head.endOffset == words[selected + 1].startOffset) {
      last = selected + 1;
      LOG_INF("DICT", "hyphen join: '%s'+'%s'", head.text ? head.text : "",
              words[selected + 1].text ? words[selected + 1].text : "");
    } else if (selected > 0 && words[selected - 1].discretionaryHyphen &&
               words[selected - 1].endOffset != UINT32_MAX &&
               words[selected - 1].endOffset == head.startOffset) {
      first = selected - 1;
      LOG_INF("DICT", "hyphen join (tail): '%s'+'%s'",
              words[selected - 1].text ? words[selected - 1].text : "", head.text ? head.text : "");
    }
  }
  std::string word;
  if (!buildSelectedText(first, last, word) || word.empty()) {
    resetCard();
    return;
  }
  // Same word already resolved — keep the cached definition (no redundant SD read).
  if (cardState_ == CardState::Ready && cardWord_ == word) return;
  cardWord_ = std::move(word);
  cardDefinition_.clear();
  cardHeadword_.clear();
  cardState_ = CardState::Looking;
  cardLookupPending_ = true;
  LOG_INF("DICT", "card lookup begin word='%s'", cardWord_.c_str());
  requestUpdate();  // paint the "Looking…" card before blocking on SD
}

void ClipSelectionActivity::runCardLookup() {
  cardLookupPending_ = false;
  if (!lookupHandler_) {
    // Integration error (handler not injected): degrade to an in-card miss,
    // never a crash — consistent with the "not found, never blank" contract.
    LOG_ERR("DICT", "card lookup: no handler injected");
    cardState_ = CardState::NotFound;
    requestUpdate();
    return;
  }
  std::string def;
  std::string head;
  const unsigned long lookupStart = millis();
  const bool ok = lookupHandler_(cardWord_.c_str(), def, head);
  const unsigned long lookupMs = millis() - lookupStart;
  if (ok && !def.empty()) {
    cardDefinition_ = std::move(def);
    cardHeadword_ = std::move(head);
    cardState_ = CardState::Ready;
    // AI-wire: cache the local result so an AI timeout/failure can restore it.
    cardLocalDefinition_ = cardDefinition_;
    cardLocalHeadword_ = cardHeadword_;
    cardHasLocalDef_ = true;
    LOG_INF("DICT", "card lookup HIT word='%s' head='%s' bytes=%u in %lums", cardWord_.c_str(),
            cardHeadword_.c_str(), (unsigned)cardDefinition_.size(), lookupMs);
  } else {
    cardHasLocalDef_ = false;
    cardState_ = CardState::NotFound;
    LOG_INF("DICT", "card lookup MISS word='%s' in %lums", cardWord_.c_str(), lookupMs);
  }
  requestUpdate();
}

std::string ClipSelectionActivity::flatDefinition() const {
  // Flatten RPD1 plain-text definition (\n separated, \x01 headword marker)
  // into a single display line. Used both to measure the card's natural width
  // and to feed wrappedText, so the two never disagree about the string.
  std::string flat;
  flat.reserve(cardDefinition_.size());
  for (const char c : cardDefinition_) {
    if (c == '\x01') continue;  // headword marker — already shown as the bold row
    flat += (c == '\n' || c == '\r') ? ' ' : c;
  }
  return flat;
}

Rect ClipSelectionActivity::cardRect() const {
  // Keep the popup width unchanged (same two-slot width as the legacy bar),
  // grow only the height upward so N definition lines fit.
  Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const auto& metrics = UITheme::getInstance().getMetrics();
  int top, right, bottom, left;
  renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  const int rightEdge = std::min(safe.x + safe.width, renderer.getScreenWidth() - right);
  const int bottomEdge = std::min(safe.y + safe.height, renderer.getScreenHeight() - bottom);
  safe.x = std::max(safe.x, left);
  safe.y = std::max(safe.y, top) + std::max(metrics.topPadding, metrics.verticalSpacing);
  safe.width = rightEdge - safe.x;
  safe.height = bottomEdge - safe.y;

  const int font = uiScaleSpec().smallFontId;
  // 000-40c1: definition text is measured with the builtin UI face directly —
  // same expression/value as drawDefinitionCard's defFont (40a-A3: measure and
  // draw must share one font). 0 means the builtin UI variant was not built.
  const int builtinUi = sdFontSystem.builtinUiFontId(1);  // 10pt slot
  const int defFont = (builtinUi != 0) ? builtinUi : uiScaleSpec().smallFontId;
  const int labelWidth = renderer.getTextWidth(font, tr(STR_LOOKUP));
  const int padding = metrics.menuSpacing;
  const int count = 2;  // same width budget as the legacy two-button bar
  // Interaction-final: the AI block grows from ~25px (label "AI" + 2*pad) to a
  // fixed CARD_AI_VIS_W=45. Grow the card by exactly that delta so the text
  // column keeps its original width — the enlarged button never eats into the
  // definition text. Still capped by the safe area.
  const int legacyWidth = count * (labelWidth + padding * 2) + padding * (count + 1);
  const int oldAiBtnW = renderer.getTextWidth(font, "AI") + padding * 2;
  // 000-40a A-3: the width used to be built from the "查词" label only, so the
  // definition never took part in it and phonetic lines were split mid-symbol.
  // Measure the flattened definition's single-line natural width and let it
  // grow the card; legacyWidth + the AI delta stays the floor (never narrower
  // than before) and the safe area stays the cap (long text wraps as usual).
  // The text column is card.width - 3*padding - CARD_AI_VIS_W (drawDefinitionCard),
  // so the content term carries 3*padding to keep a one-line def unwrapped.
  const std::string flat = flatDefinition();
  // 000-40c1: measure the definition with defFont (same face drawDefinitionCard
  // draws with), so natural width and the rendered glyphs stay in sync.
  const int naturalW = flat.empty() ? 0 : renderer.getTextWidth(defFont, flat.c_str());
  const int contentW = naturalW + padding * 3 + CARD_AI_VIS_W;
  const int baselineW = legacyWidth + std::max(0, CARD_AI_VIS_W - oldAiBtnW);
  const int width = std::min(safe.width, std::max(baselineW, contentW));
  const int lineH = renderer.getLineHeight(font);
  const int height = padding * 2 + lineH * (1 + CARD_MAX_DEF_LINES);  // headword row + N def lines

  int first = std::min(rangeStart, selected);
  const int last = std::max(rangeStart, selected);
  while (first < last && words[first].pageOffset < currentPageOffset) ++first;
  return selectionGeometry::actions(safe, selectionTop(), height + padding * 2, metrics.verticalSpacing, width,
                                    words[first].x - padding);
}

Rect ClipSelectionActivity::cardAiButtonRect(const Rect& card) const {
  // Interaction-final: fixed 45x40 visual block, pinned to the card's
  // bottom-right with the normal padding gutter. No longer sized by the "AI"
  // label metrics (~25x20) and no longer vertically centered.
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int padding = metrics.menuSpacing;
  const int x = card.x + card.width - padding - CARD_AI_VIS_W;
  const int y = card.y + card.height - padding - CARD_AI_VIS_H;
  return Rect{x, y, CARD_AI_VIS_W, CARD_AI_VIS_H};
}

Rect ClipSelectionActivity::cardAiHitRect(const Rect& card) const {
  // Hit target is decoupled and larger than the drawing: 60x55 (visual 45x40).
  // Growth is biased right/down; only CARD_AI_HIT_LEFT_UP=5px goes left/up.
  //
  //   hit.x      = vis.x - 5        (5px left, inside the gutter, not text)
  //   hit.y      = vis.y - 5        (5px up, inside the button's own column)
  //   hit.right  = vis.right + 10   (right: into the card margin)
  //   hit.bottom = vis.bottom + 10  (down:  into the card margin)
  //
  // With menuSpacing=8 the visual block's right/bottom sit at card.right-8 /
  // card.bottom-8, so the hit rect ends at card.right+2 / card.bottom+2 —
  // i.e. ~2px past the card edge. That sliver is card margin, never text.
  // The text area ends at vis.x-padding = hit.x-3 in drawDefinitionCard, so no
  // point is ever in both the AI hit rect and the clickable text region.
  const Rect vis = cardAiButtonRect(card);
  return Rect{vis.x - CARD_AI_HIT_LEFT_UP, vis.y - CARD_AI_HIT_LEFT_UP, CARD_AI_HIT_W, CARD_AI_HIT_H};
}

int ClipSelectionActivity::aiButtonAt(const int x, const int y) const {
  if (cardState_ == CardState::Hidden) return -1;
  const Rect card = cardRect();
  const Rect hit = cardAiHitRect(card);
  // Three mutually-exclusive regions, checked in this order:
  //   1) AI hit rect (60x55) -> AI query. Its left edge is vis.x-5; the text
  //      area is clipped to end at vis.x-padding = hit.x-3, so a point inside
  //      'hit' can never also be inside the clickable text area.
  //   2) remaining card body -> full-screen local definition.
  //   3) outside the card -> cancel.
  // Because the hit rect is tested FIRST, a tap in the overlap with the card
  // (which includes the whole visual block and its margin) can only ever fire
  // AI, never the local dictionary page. No tap can trigger two actions.
  return selectionGeometry::contains(hit, x, y) ? 0 : -1;
}

// AI-wire: fire the real 0x1A scene push for the selected word. The host-injected
// handler owns the page context (ctx/wordOff) and calls scenepush::emitScene(),
// whose own log already carries opcode/payload/frames/word/wordOffset/result.
void ClipSelectionActivity::beginAiQuery() {
  if (aiWaiting_ || cardWord_.empty()) return;

  // bit2 batch: multi-word restriction removed — every selection may query AI.
  // The host splits the first-word anchor from the full-passage ctx and tags
  // PSC_FLAG_EXCERPT; no malformed "whole passage clamped into word" frame.
  aiCtxTruncated_ = false;

  if (!aiSendHandler_) {
    LOG_ERR("AI", "AI button tapped but no send handler injected");
    aiFeedbackUntil_ = millis() + AI_FEEDBACK_MS;
    requestUpdate();
    return;
  }
  const int frames = aiSendHandler_(cardWord_.c_str(), cardWord_.size(), aiCtxTruncated_);
  if (frames <= 0) {
    // Gated (no peer / not registered): nothing will come back — don't hang.
    LOG_INF("AI", "card AI gated frames=0 -> keep local def, no wait");
    aiFeedbackUntil_ = millis() + AI_FEEDBACK_MS;
    requestUpdate();
    return;
  }
  // Snapshot the last committed generation; only a STRICTLY NEWER one counts
  // as this query's answer (generation advances after decode+screen-apply, so
  // there is no publish/pump race and no stale-frame false positive).
  uint32_t baseGen = 0;
  aireceivesink::latestFrame(nullptr, 0, nullptr, 0, &baseGen);
  // S0 (b65): a re-query after cancel must not snap back below the discard
  // floor left by the cancelled query; otherwise a late reply in the gap could
  // exceed this stale baseGen. Clamp so gen <= floor stays rejected by poll.
  const uint32_t floor = aireceivesink::discardFloor();
  if (baseGen < floor) baseGen = floor;
  aiWaitBaseGen_ = baseGen;
  aiQueryStartMs_ = millis();
  aiWaiting_ = true;
  cardState_ = CardState::AiPending;
  aiFeedbackUntil_ = millis() + AI_FEEDBACK_MS;
  LOG_INF("AI", "card AI query sent frames=%d baseGen=%u -> AiPending (timeout=%lums)",
          frames, baseGen, AI_QUERY_TIMEOUT_MS);
  requestUpdate();
}

// AI-wire: called from loop() while aiWaiting_. main.cpp's aireceivesink::pump()
// already decoded any fresh 0x07 into the ring; we read the single-frame answer
// and replace the card body. A strictly newer generation is the ceiling guard;
// the timeout guarantees the card can never stay blank/stuck.
void ClipSelectionActivity::pollAiResult() {
  // Plan B REQ2: surface a 0x08 reassembly failure IMMEDIATELY (no silent 15s
  // wait). takeSegError() is generation-deduped; the full-screen page shows a
  // local prompt from segError.
  aireceivesink::SegErrorInfo segErr;
  if (aireceivesink::takeSegError(&segErr)) {
    aiWaiting_ = false;
    LOG_INF("AI", "card AI seg error=%u gen=%u after %lums -> explicit prompt page",
            (unsigned)segErr.code, segErr.generation, millis() - aiQueryStartMs_);
    ActivityResult result;
    AiDefinitionResult aiResult;
    aiResult.headword = cardHeadword_.empty() ? cardWord_ : cardHeadword_;
    aiResult.definition.clear();
    aiResult.truncated = false;
    aiResult.segError = static_cast<int>(segErr.code);
    result.data = std::move(aiResult);
    setResult(std::move(result));
    finish();
    return;
  }

  char word[64] = {};
  // Plan B: heap-backed (std::string) so an 8192B reassembled def never sits on
  // the 8KB activity stack. Was `char def[512]` (a hard truncation point).
  std::string def;
  def.resize(aireceivesink::AI_FULL_DEF_MAX);
  uint32_t generation = aiWaitBaseGen_;
  // Use latestFrame() (single 0x07 answer OR reassembled 0x08 full def), NOT
  // latest() which returns the append/reflow history.
  // S0 (b65): gen must clear BOTH this query's baseGen and the sticky cancel
  // floor. The floor closes the cancel-then-refast gap where a cancelled
  // query's late reply lands after a fresh Activity snapshotted a stale baseGen.
  if (aireceivesink::latestFrame(word, sizeof(word), &def[0], def.size(), &generation) &&
      generation > aiWaitBaseGen_ &&
      generation > aireceivesink::discardFloor()) {
    const unsigned long elapsed = millis() - aiQueryStartMs_;
    aiWaiting_ = false;
    def.resize(std::strlen(def.c_str()));  // trim to actual bytes
    LOG_INF("AI", "card AI result gen=%u word='%s' bytes=%u in %lums -> full-screen AI def page (truncated=%d)",
            generation, word[0] ? word : cardWord_.c_str(), (unsigned)def.size(), elapsed,
            aiCtxTruncated_ ? 1 : 0);
    // AI result goes to a full-screen paged reader, not the small card. Hand it
    // via result; the reader launches DictionaryDefinitionActivity so its parent
    // is the reader -> Back returns to the exact reading position.
    ActivityResult result;
    AiDefinitionResult aiResult;
    aiResult.headword = word[0] ? word : cardHeadword_;
    if (aiResult.headword.empty()) aiResult.headword = cardWord_;
    aiResult.definition = std::move(def);
    aiResult.truncated = aiCtxTruncated_;
    result.data = std::move(aiResult);
    setResult(std::move(result));
    finish();
    return;
  }
  if (millis() - aiQueryStartMs_ >= AI_QUERY_TIMEOUT_MS) {
    LOG_INF("AI", "card AI timeout after %lums -> fallback to local def", millis() - aiQueryStartMs_);
    restoreLocalDef();
  }
}

// AI-wire: restore the cached local definition (or the not-found state) so the
// card is never blank after a failed/timed-out AI query.
void ClipSelectionActivity::restoreLocalDef() {
  aiWaiting_ = false;
  if (cardHasLocalDef_) {
    cardDefinition_ = cardLocalDefinition_;
    cardHeadword_ = cardLocalHeadword_;
    cardState_ = CardState::Ready;
  } else {
    cardDefinition_.clear();
    cardHeadword_.clear();
    cardState_ = CardState::NotFound;  // literal "未找到该词" — never blank
  }
  requestUpdate();
}

// Card body tap: hand the FULL local definition to the reader, which launches
// the same full-screen DictionaryDefinitionActivity used for AI answers (page
// header prefix differs: "DICT " vs "AI "). We finish() this selection card so
// the full-screen viewer's parent is the reader itself — Back returns to the
// exact reading position and never reopens the card. Only Ready cards with a
// cached local def reach here (see handleInput hit regions).
void ClipSelectionActivity::openFullDefinition() {
  if (cardState_ != CardState::Ready || !cardHasLocalDef_ || cardDefinition_.empty()) return;
  LOG_INF("DICT", "card body tap -> full-screen local def head='%s' bytes=%u",
          cardHeadword_.c_str(), (unsigned)cardDefinition_.size());
  ActivityResult result;
  LocalDefinitionResult localResult;
  localResult.headword = cardHeadword_.empty() ? cardWord_ : cardHeadword_;
  localResult.definition = cardDefinition_;  // full, untruncated (card only showed a 4-line preview)
  result.data = std::move(localResult);
  setResult(std::move(result));
  finish();
}

void ClipSelectionActivity::drawDefinitionCard() const {
  const Rect card = cardRect();
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int font = uiScaleSpec().smallFontId;
  // 000-40c1: definition text draws with the builtin UI face directly. It covers
  // the whole definition string (30/31 codepoints in cmap, remainder via PIF1
  // secondary), so the string-level resolveChain stops hijacking the line to an
  // SD cpfont that claims IPA/Spacing-Modifier coverage but cannot rasterize it.
  // Same expression as cardRect's defFont; 0 falls back to the status quo.
  const int builtinUi = sdFontSystem.builtinUiFontId(1);  // 10pt slot
  const int defFont = (builtinUi != 0) ? builtinUi : uiScaleSpec().smallFontId;
  const int lineH = renderer.getLineHeight(font);
  const int padding = metrics.menuSpacing;

  // Card body: white rounded rect with a thin border (matches action-bar look).
  renderer.fillRoundedRect(card.x, card.y, card.width, card.height, metrics.controlRadius, Color::White);
  renderer.drawRoundedRect(card.x, card.y, card.width, card.height, 1, metrics.controlRadius, true);

  // Left/main text area occupies everything except the right AI column. It is
  // unchanged from the baseline: clipped to the VISUAL button's left edge minus
  // one padding gutter. The decoupled hit rect extends only 5px left into that
  // gutter (never over a glyph), so text width is identical to the old build —
  // the enlarged button and larger target cost the definition ZERO width.
  const Rect ai = cardAiButtonRect(card);
  const int textX = card.x + padding;
  const int textY = card.y + padding;
  const int textW = std::max(16, ai.x - padding - textX);

  // diag-mtu (temporary): a rejection notice overrides the card text area for a
  // few seconds; the state machine and local definition are left untouched.
  const bool showNotice = !cardNotice_.empty() && millis() < aiFeedbackUntil_;
  if (showNotice) {
    renderer.drawText(font, textX, textY, cardNotice_.c_str(), true, EpdFontFamily::REGULAR);
  } else {
  switch (cardState_) {
    case CardState::Looking: {
      renderer.drawText(font, textX, textY, tr(STR_DICT_LOOKING_UP), true, EpdFontFamily::REGULAR);
      break;
    }
    case CardState::AiPending:
    case CardState::Ready: {
      // Interaction-final: during an AI wait the text area KEEPS the local
      // dictionary definition — the card never goes blank/"AI..."-only. The
      // busy indicator moved into the AI block itself (see below). A Ready
      // card and an AiPending card with a cached local def render identically.
      if (cardHasLocalDef_ && !cardDefinition_.empty()) {
        // SD-card fonts need glyphs built before drawText; include BOLD for the
        // headword row (same 0x03 mask the definition viewer uses).
        if (renderer.isSdCardFont(font)) {
          renderer.ensureSdCardFontReady(font, cardDefinition_.c_str(), 0x03 /* REGULAR + BOLD */);
          renderer.ensureSdCardFontReady(font, cardHeadword_.c_str(), 0x03);
        }
        // Headword row (bold) — use matched headword, fall back to the selected word.
        const char* head = cardHeadword_.empty() ? cardWord_.c_str() : cardHeadword_.c_str();
        renderer.drawText(font, textX, textY, head, true, EpdFontFamily::BOLD);
        // Flatten RPD1 plain-text definition (\n separated, \x01 headword marker)
        // into wrapped lines; overflow is ellipsised by wrappedText at N lines.
        // 000-40a A-3: same helper cardRect() measures with, so width and
        // wrapping can never see different strings.
        const std::string flat = flatDefinition();
        const auto lines = renderer.wrappedText(defFont, flat.c_str(), textW, CARD_MAX_DEF_LINES, EpdFontFamily::REGULAR);
        int y = textY + lineH;
        for (const auto& line : lines) {
          if (y + lineH > card.y + card.height) break;
          renderer.drawText(defFont, textX, y, line.c_str(), true, EpdFontFamily::REGULAR);
          y += lineH;
        }
      } else {
        // No cached local def (e.g. a NotFound card that still fired AI): keep
        // the literal not-found text, never blank, and never a wait glyph here.
        renderer.drawText(font, textX, textY, "未找到该词", true, EpdFontFamily::REGULAR);
      }
      break;
    }
    case CardState::NotFound: {
      // Product requirement: never blank — show the literal "未找到该词".
      renderer.drawText(font, textX, textY, "未找到该词", true, EpdFontFamily::REGULAR);
      break;
    }
    case CardState::Error: {
      renderer.drawText(font, textX, textY, tr(STR_DICT_ERROR), true, EpdFontFamily::REGULAR);
      break;
    }
    case CardState::Hidden:
    default:
      break;
  }
  }  // diag-mtu notice else

  // AI block (interaction-final): a static light-grey fill + faint border give
  // an ink-screen affordance (no hover feedback on EPD). During an AI wait it
  // inverts and shows "AI..." INSIDE the block — the text area keeps the local
  // definition, so the card is never blank. Ruling: ASCII wait glyph only, so
  // a stripped SD-card font can never turn it into tofu.
  const bool waiting = (cardState_ == CardState::AiPending);
  const bool pressed = waiting || (millis() < aiFeedbackUntil_);
  renderer.fillRoundedRect(ai.x, ai.y, ai.width, ai.height, metrics.controlRadius,
                           pressed ? Color::Black : Color::LightGray);
  renderer.drawRoundedRect(ai.x, ai.y, ai.width, ai.height, 1, metrics.controlRadius, true);
  UITheme::drawCenteredWrappedText(renderer, ai, font, waiting ? "AI..." : "AI", 1, !pressed,
                                   EpdFontFamily::REGULAR, UITheme::TextVerticalAlignment::CENTER);
}

void ClipSelectionActivity::drawSelection() const {
  const int offset = textOffset();
  const int offsetX = textXOffset();
  const int first = rangeStart < 0 ? selected : std::min(rangeStart, selected);
  const int last = rangeStart < 0 ? selected : std::max(rangeStart, selected);
  const WordBox* previous = nullptr;
  for (int i = first; i <= last; ++i) {
    const WordBox& word = words[i];
    if (word.pageOffset != currentPageOffset) continue;
    if (previous) ditherGapBetween(*previous, word, offsetX, offset);
    renderer.fillRectDither(word.x + offsetX, word.y + offset, word.width, word.height, Color::LightGray,
                            GfxRenderer::DitherMode::PreserveInk);
    previous = &word;
  }
  if (rangeStart >= 0 && mappedInput.hasTouch()) {
    if (words[first].pageOffset == currentPageOffset)
      GUI.drawSelectionHandle(renderer, handleRect(first, true), !words[first].isRtl);
    if (words[last].pageOffset == currentPageOffset)
      GUI.drawSelectionHandle(renderer, handleRect(last, false), words[last].isRtl);
    if (!touchDragSelecting) {
      if (cardState_ != CardState::Hidden) {
        drawDefinitionCard();  // design-correct v3: left definition text + right AI button
      } else {
        GUI.drawSelectionActions(renderer, actionRect(), actionCount(), firstAction());
      }
    }
  } else {
    const WordBox& cursor = words[selected];
    renderer.drawRect(cursor.x + offsetX, cursor.y + offset, cursor.width, cursor.height, true);
  }
}

void ClipSelectionActivity::render(RenderLock&&) {
  if (actionPopup.processRender(renderer, mappedInput)) {
    lastRenderedPageOffset = -1;
    return;
  }

  if (renderIncremental()) {
    return;
  }

  const int offset = textOffset();
  const int offsetX = textXOffset();
  renderer.clearScreen();
  const auto clip = renderer.getClipRect();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  renderer.setClipRect(safe.x, safe.y, safe.width, safe.height);
  auto* fcm = renderer.getFontCacheManager();
  auto scope = fcm->createPrewarmScope();
  pageAt(currentPageOffset).render(renderer, fontId, marginLeft + offsetX, marginTop + offset);
  scope.endScanAndPrewarm();
  pageAt(currentPageOffset).render(renderer, fontId, marginLeft + offsetX, marginTop + offset);
  if (wordCount != 0) drawSelection();
  renderer.setClipRect(clip[0], clip[1], clip[2], clip[3]);

  const auto labels = mappedInput.mapLabels(
      tr(STR_BACK), rangeStart < 0 ? tr(STR_SELECT) : (isLookup() ? tr(STR_LOOKUP) : tr(STR_DONE)), tr(STR_DIR_LEFT),
      tr(STR_DIR_RIGHT));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();

  lastRenderedPageOffset = currentPageOffset;
  lastRenderedTextOffset = offset;
  lastRenderedTextXOffset = offsetX;
  lastRenderedRangeStart = rangeStart;
  lastRenderedSelected = selected;
}
