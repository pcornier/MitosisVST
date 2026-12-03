#if defined(__MINGW32__)
/*
  MinGW-w64 compatibility definitions.

  GCC's DEFINE_GUID only declares the GUID; the definition must come from an
  import library. MinGW-w64's uuid library defines CLSID_D2D1OpacityMetadata
  but omits CLSID_D2D1Opacity, which JUCE's Direct2D image pipeline uses.
*/

#include <windows.h>
#include <d2d1effects.h>

extern "C" const GUID CLSID_D2D1Opacity =
{
    0x811d79a4, 0xde28, 0x4454,
    { 0x80, 0x94, 0xc6, 0x46, 0x85, 0xf8, 0xbd, 0x4c }
};

#endif
