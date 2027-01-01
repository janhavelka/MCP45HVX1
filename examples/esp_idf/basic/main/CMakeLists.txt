set(common "../../../common")
idf_component_register(
  SRCS "main.cpp" "${common}/Mcp45hvx1Console.cpp" "${common}/testkit/testkit_console.cpp"
  INCLUDE_DIRS "." "${common}"
)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra)

include("${common}/testkit/testkit_git.cmake")
testkit_git(${COMPONENT_LIB} MCP45HVX1)
