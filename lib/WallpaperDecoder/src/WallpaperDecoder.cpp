/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * 000-39b2 · WallpaperDecoder 流式层：HalFile + InflateStream + strip 回调。
 * 纯逻辑（门禁/排序/换序打包/CRC）来自 WallpaperDecoder.h，host 可独立测。
 *
 * 职责边界：只解码。不碰文件读写（HalFile 由调用方打开传入）、不做 ACK、不做上屏。
 * 逐 80 行 strip 交付：调用方写完平面即可释放，再要下一条 —— 峰值仅
 *   两平面 strip(96×80×2≈15KB) + inflate 流式(32KB+8KB) + 行缓冲，无整屏缓冲。
 */
#include "WallpaperDecoderApi.h"

#include <InflateStream.h>
#include <Logging.h>
#include <esp_heap_caps.h>  // 000-39b3d 改动2/3: 显式 PSRAM 分配 + OOM 时查可用量

#include <cstdlib>
#include <cstring>

namespace wallpaper {

namespace {

// 000-39b3c · 根治 BLE host task 栈溢出（stack canary watchpoint）。
// 原实现把 18.9KB 的 strip/行缓冲开成 decodeWallpaper() 的局部数组，而
// validateWallpaperFile() 由 rxEnd() 在 NimBLE host task（栈 4–6KB）上同步调用，
// 第一帧 IDAT 就写穿栈。现把全部大缓冲集中到一次堆分配：栈上只留一个指针，
// 用完即 free（非 static，不永久占 RAM，两个调用者并发安全）。
constexpr uint32_t kPlaneRowBytes = kWpWidth / 8;                       // 96
constexpr size_t kStripBytes = static_cast<size_t>(kPlaneRowBytes) * kWpStripRows;  // 7680

struct DecodeScratch {
  uint8_t header[kWpHeaderBytes];  // 57 —— PNG 头也搬走：崩溃栈不再出现 89 50 4E 47
  uint8_t order[4];                // 4
  uint8_t rawRow[kWpWidth];        // 768
  uint8_t remappedRow[kWpWidth];   // 768
  uint8_t lsbStrip[kStripBytes];   // 7680
  uint8_t msbStrip[kStripBytes];   // 7680
  uint8_t fillBuf[2048];           // 2048 —— IO bounce，与 InflateStream 同范式
};                                  // 19005 B ≈ 18.5KB，全部在堆（uint8_t 数组无对齐填充）

// 栈上 4/8B guard：任何 return 路径都自动 free 工作区。
class ScratchGuard {
 public:
  explicit ScratchGuard(DecodeScratch* p) : p_(p) {}
  ~ScratchGuard() { std::free(p_); }
  ScratchGuard(const ScratchGuard&) = delete;
  ScratchGuard& operator=(const ScratchGuard&) = delete;
 private:
  DecodeScratch* p_;
};

bool readBE32(HalFile& f, uint32_t& v) {
  uint8_t b[4];
  if (f.read(b, 4) != 4) return false;
  v = (static_cast<uint32_t>(b[0]) << 24) | (static_cast<uint32_t>(b[1]) << 16) |
      (static_cast<uint32_t>(b[2]) << 8) | b[3];
  return true;
}

// 注：壁纸规格（APK 保证）每行 filter 恒为 0x00；x4 断言要求非 0 filter 直接拒收。
// 故本解码器不做 SUB/UP/AVG/PAETH 反滤波——保留 F_NONE 语义即可。

// 找下一个 IDAT chunk，跳过 ancillary（含 tRNS：忽略不报错）与其他 chunk。
// 前置 57 字节已消费，调用前 file 停在第 57 字节处（PLTE 的 CRC 之后）。
bool findNextIdat(HalFile& f, uint32_t& chunkRemaining) {
  while (true) {
    uint32_t len;
    if (!readBE32(f, len)) return false;
    uint8_t type[4];
    if (f.read(type, 4) != 4) return false;
    if (type[0] == 'I' && type[1] == 'D' && type[2] == 'A' && type[3] == 'T') {
      chunkRemaining = len;
      return true;
    }
    if (type[0] == 'I' && type[1] == 'E' && type[2] == 'N' && type[3] == 'D') return false;
    if (!f.seekCur(static_cast<int64_t>(len) + 4)) return false;  // data + CRC
  }
}

// 000-39b3c: buf 改为指向堆工作区，FillCtx 自身保持小栈帧（3 字段 + 1 指针）。
struct FillCtx {
  HalFile* file;
  uint32_t chunkRemaining;
  bool finished;
  uint8_t* buf;       // 指向 DecodeScratch::fillBuf（堆）
  size_t bufCap;      // 2048
};

size_t fillCallback(void* vctx, const uint8_t** data) {
  auto* ctx = static_cast<FillCtx*>(vctx);
  if (ctx->finished) return 0;
  while (ctx->chunkRemaining == 0) {
    if (!ctx->file->seekCur(4)) { ctx->finished = true; return 0; }  // 跳过上一个 IDAT 的 CRC
    if (!findNextIdat(*ctx->file, ctx->chunkRemaining)) { ctx->finished = true; return 0; }
  }
  size_t want = ctx->bufCap;
  if (want > ctx->chunkRemaining) want = ctx->chunkRemaining;
  const int n = ctx->file->read(ctx->buf, want);
  if (n <= 0) { ctx->finished = true; return 0; }
  ctx->chunkRemaining -= static_cast<uint32_t>(n);
  *data = ctx->buf;
  return static_cast<size_t>(n);
}

}  // namespace

// 主解码入口。file 必须已定位在 PNG 起始（offset 0）。
// 内部读 57 字节前门禁 → 排序 → 逐 strip 解压/反滤波/换序打包 → 回调。
DecodeResult decodeWallpaper(HalFile& file, StripSink sink, void* sinkCtx) {
  DecodeResult result{kWpUnusable, kWpStageHeader, 0, {}, {}, {}};

  // 000-39b3c: 18.9KB 大缓冲一次性从堆取，栈帧降到 ~百字节。
  // 000-39b3d 改动2: 显式 PSRAM —— 判据 8 实证 std::malloc(19005) 落 PSRAM
  //   （sdkconfig.h:888 CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=4096），把隐式依赖变代码契约。
  //   失败不 fallback 内部 RAM：失败路径唯一，内存紧张时行为可预测。
  // 000-39b3d 改动3: OOM 独立 stage=memory，不再与 header 门禁混同，日志带 need/maxalloc/psram_free。
  DecodeScratch* sc = static_cast<DecodeScratch*>(
      heap_caps_malloc(sizeof(DecodeScratch), MALLOC_CAP_SPIRAM));
  if (!sc) {
    const size_t need = sizeof(DecodeScratch);
    const size_t maxalloc = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    const size_t psram_free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    LOG_ERR("WALL", "WALLPAPER_ERR code=%u stage=memory need=%u maxalloc=%u psram_free=%u",
            static_cast<unsigned>(kWpUnusable), static_cast<unsigned>(need),
            static_cast<unsigned>(maxalloc), static_cast<unsigned>(psram_free));
    result.stage = kWpStageMemory;
    return result;
  }
  ScratchGuard guard(sc);

  uint8_t* const header = sc->header;
  if (file.read(header, kWpHeaderBytes) != kWpHeaderBytes) return result;

  WpMeta meta;
  if (checkHeader(header, meta) != kWpOk) return result;

  uint8_t* const order = sc->order;
  if (sortPalette(header + kPlteDataOffset, order) != kWpOk) {
    result.stage = kWpStagePlte;
    return result;
  }

  // 定位 IDAT：前置 57 字节后紧跟的可能是 tRNS 等 ancillary，findNextIdat 会跳过。
  FillCtx fillCtx{&file, 0, false, sc->fillBuf, sizeof(sc->fillBuf)};
  if (!findNextIdat(file, fillCtx.chunkRemaining)) return result;

  InflateStream reader;
  if (!reader.init(true)) return result;  // streaming：32KB window（loan 拿不到走 heap）
  reader.setFill(fillCallback, &fillCtx);
  reader.setZlibWrapped();

  const uint32_t rowBytes = kWpWidth;                 // bitDepth=8/colorType=3：每像素 1 字节索引
  uint8_t* const rawRow = sc->rawRow;
  uint8_t* const remappedRow = sc->remappedRow;       // 换序后 code，CRC 覆盖它（x8）
  uint8_t* const lsbStrip = sc->lsbStrip;             // 96×80 = 7680
  uint8_t* const msbStrip = sc->msbStrip;

  uint32_t crc = 0;
  uint16_t y = 0;
  bool aborted = false;
  int segIdx = 0;  // 000-39b2b: 当前段号 0..6，每满一段边界采一次累计 CRC

  while (y < kWpHeight) {
    const int rows = (kWpHeight - y < kWpStripRows) ? (kWpHeight - y) : kWpStripRows;
    std::memset(lsbStrip, 0, kStripBytes);
    std::memset(msbStrip, 0, kStripBytes);

    for (int r = 0; r < rows; ++r) {
      uint8_t filter;
      if (!reader.read(&filter, 1)) { reader.deinit(); result.stage = kWpStageRowCount; return result; }  // 截断
      if (filter != 0) { reader.deinit(); result.stage = kWpStageFilter; return result; }  // x4
      if (!reader.read(rawRow, rowBytes)) { reader.deinit(); result.stage = kWpStageRowCount; return result; }  // 截断

      // rawRow 即反滤波后的索引原值（filter=0 无需反滤波）；
      // 绝不经过灰度转换（那是 8bit 灰度，不是索引）——陷阱条目。

      if (remapRow(rawRow, order, lsbStrip + static_cast<size_t>(r) * kPlaneRowBytes,
                   msbStrip + static_cast<size_t>(r) * kPlaneRowBytes,
                   remappedRow) != kWpOk) {
        reader.deinit();
        result.stage = kWpStageIndex;
        return result;  // x5：索引越界，不上屏
      }
      crc = crc32Update(crc, remappedRow, rowBytes);  // x8：CRC 覆盖换序后索引（真正上屏内容）

      // 000-39b2b: 段末采累计 CRC（S1..S6=每80行，S7=第480..551共72行，写死）。
      // 用 segRowRange 的 end 判定，最后一段 end=551，绝不切到 560。
      if (segIdx < 7 && static_cast<uint16_t>(y + r) == segRowRange(segIdx).end) {
        result.seg[segIdx] = crc;
        ++segIdx;
      }

      // 只留首行/末行的换序副本用于 IDX_HEAD/IDX_TAIL（16B×2，不整图入内存）。
      if (y == 0 && r == 0)
        std::memcpy(result.head, remappedRow, kWpHeadTailBytes);
      if (y + rows == kWpHeight && r == rows - 1)
        std::memcpy(result.tail, remappedRow + rowBytes - kWpHeadTailBytes, kWpHeadTailBytes);
    }

    if (!sink(sinkCtx, y, static_cast<uint8_t>(rows), lsbStrip, msbStrip)) {
      aborted = true;
      result.stage = kWpStageRefresh;
      break;
    }
    y += static_cast<uint16_t>(rows);
  }
  // x3/y1：553 行拒收。写满 552 行后再尝试读一行的 filter；若还能读出数据，
  // 说明源图行数超过 552（zlib 流未结束）→ 判 unusable，调用方不会 displayGrayBuffer，屏幕保持。
  // 判定走 header 纯函数 classifyExtraRow，host 行为向可喂 true/false。
  if (!aborted && y == kWpHeight) {
    uint8_t extra;
    const bool readable = reader.read(&extra, 1);
    if (classifyExtraRow(readable) == kWpUnusable) {  // host y1 行为向测的同一函数
      aborted = true;
      result.stage = kWpStageRowCount;
    }
  }
  reader.deinit();

  if (aborted || y != kWpHeight) return result;
  result.code = kWpOk;
  result.stage = kWpStageNone;
  result.idxCrc = crc;
  return result;
}

}  // namespace wallpaper
