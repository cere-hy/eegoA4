// 000-40a A-2: the one TU that owns the UIIcon -> bitmap switch. Keeping it
// non-inline means the icon arrays behind it are emitted once, not once per
// including translation unit (the cover-grid TU does not otherwise need
// wifi/hotspot/recent/push bitmaps).

#include "components/themes/UIIconMap.h"

#include "components/icons/blocks.h"
#include "components/icons/book.h"
#include "components/icons/folder.h"
#include "components/icons/hotspot.h"
#include "components/icons/library.h"
#include "components/icons/push.h"
#include "components/icons/recent.h"
#include "components/icons/settings2.h"
#include "components/icons/transfer.h"
#include "components/icons/wifi.h"

const uint8_t* iconForName(UIIcon icon) {
  switch (icon) {
    case UIIcon::Folder:
      return FolderIcon;
    case UIIcon::Book:
      return BookIcon;
    case UIIcon::Recent:
      return RecentIcon;
    case UIIcon::Settings:
      return Settings2Icon;
    case UIIcon::Transfer:
      return TransferIcon;
    case UIIcon::Library:
      return LibraryIcon;
    case UIIcon::Plugins:
      return BlocksIcon;
    case UIIcon::Wifi:
      return WifiIcon;
    case UIIcon::Hotspot:
      return HotspotIcon;
    case UIIcon::Bookmark:
      return nullptr;  // B2: 书签图标资源已删, 枚举保留兼容, 不画
    case UIIcon::Blocks:
      return BlocksIcon;
    case UIIcon::Push:
      return PushIcon;  // b65-s3c-pf3 P1: PUSH inbox icon (was UIIcon::Text → nullptr → no icon)
    default:
      return nullptr;
  }
}
