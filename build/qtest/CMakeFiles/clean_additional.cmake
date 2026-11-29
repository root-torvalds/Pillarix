# Additional clean files
cmake_minimum_required(VERSION 3.16)

if("${CONFIG}" STREQUAL "" OR "${CONFIG}" STREQUAL "Release")
  file(REMOVE_RECURSE
  "CMakeFiles/qpillarix_autogen.dir/AutogenUsed.txt"
  "CMakeFiles/qpillarix_autogen.dir/ParseCache.txt"
  "CMakeFiles/qtest_autogen.dir/AutogenUsed.txt"
  "CMakeFiles/qtest_autogen.dir/ParseCache.txt"
  "qpillarix_autogen"
  "qtest_autogen"
  )
endif()
