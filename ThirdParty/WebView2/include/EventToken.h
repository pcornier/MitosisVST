#pragma once

// MinGW-w64 9.x does not ship the Windows SDK EventToken.h. The only symbol
// WebView2.h needs from it is EventRegistrationToken, which this MinGW release
// already declares in windows.foundation.h.
#include <windows.foundation.h>
