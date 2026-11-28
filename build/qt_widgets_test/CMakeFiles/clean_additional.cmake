# Additional clean files
cmake_minimum_required(VERSION 3.16)

if("${CONFIG}" STREQUAL "" OR "${CONFIG}" STREQUAL "Release")
  file(REMOVE_RECURSE
  "CMakeFiles/qpillarix_autogen.dir/AutogenUsed.txt"
  "CMakeFiles/qpillarix_autogen.dir/ParseCache.txt"
  "CMakeFiles/test_qt_widgets_autogen.dir/AutogenUsed.txt"
  "CMakeFiles/test_qt_widgets_autogen.dir/ParseCache.txt"
  "qpillarix_autogen"
  "test_qt_widgets_autogen"
  )
endif()
