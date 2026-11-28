# Additional clean files
cmake_minimum_required(VERSION 3.16)

if("${CONFIG}" STREQUAL "" OR "${CONFIG}" STREQUAL "Release")
  file(REMOVE_RECURSE
  "CMakeFiles/pillarix_shell_autogen.dir/AutogenUsed.txt"
  "CMakeFiles/pillarix_shell_autogen.dir/ParseCache.txt"
  "CMakeFiles/qpillarix_autogen.dir/AutogenUsed.txt"
  "CMakeFiles/qpillarix_autogen.dir/ParseCache.txt"
  "pillarix_shell_autogen"
  "qpillarix_autogen"
  )
endif()
