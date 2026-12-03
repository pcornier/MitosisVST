/*
  MSVC generates its own application manifest. Declaring the Common Controls
  v6 dependency with a linker pragma avoids embedding a second MANIFEST
  resource (which causes CVT1100: duplicate resource).
*/
#if defined(_MSC_VER)
 #pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#endif
