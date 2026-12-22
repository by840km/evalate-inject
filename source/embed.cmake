file(TO_CMAKE_PATH "${INPUT}" PAYLOAD)
file(WRITE "${OUTPUT}" "#pragma code_page(65001)\n101 RCDATA \"${PAYLOAD}\"\n")
