# Additional clean files
cmake_minimum_required(VERSION 3.16)

if("${CONFIG}" STREQUAL "" OR "${CONFIG}" STREQUAL "Release")
  file(REMOVE_RECURSE
  "CMakeFiles/de_files_autogen.dir/AutogenUsed.txt"
  "CMakeFiles/de_files_autogen.dir/ParseCache.txt"
  "CMakeFiles/qpillarix_autogen.dir/AutogenUsed.txt"
  "CMakeFiles/qpillarix_autogen.dir/ParseCache.txt"
  "de_files_autogen"
  "qpillarix_autogen"
  )
endif()
