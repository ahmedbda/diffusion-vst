# Diffusion and IPlugEffect use native IGraphics. Satisfy the guard in iPlug2's IPlug.cmake
# so configuration skips the unused WIL and WebView2 SDK downloads on Windows.
if(WIN32 AND NOT TARGET iPlug2::Extras::IWebViewControl)
  add_library(iPlug2::Extras::IWebViewControl INTERFACE IMPORTED)
endif()
