#pragma once
// The composer's messages, shared by its desktop (ComposerWindow.cpp) and
// touch (ComposerWindowMobile.cpp) layouts.
#include <SupportDefs.h>

namespace mail::ui {
enum:uint32 { kChanged='cedt',kSave='csav',kSend='csnd',kAttach='catt',kRemove='crem',kInline='cinl',kDiscard='cdsc',
    kBold='cbld',kItalic='cita',kUnderline='cund',kEmoji='cemo',kLink='clnk',kLinkDone='clnd',kCut='ccut',kCopy='ccpy',kPaste='cpst',
    kFileSelected='casl',kPreview='capr',
    // The touch layout's own.
    kDiscardNow='cdsN',kMobileCancel='cmCN',kMobileMore='cmMR',kMobileFormat='cmFM',kMobileBcc='cmBC' };
}
