# Writes a file into a C source as a byte array (fonts, romsets.json): cmake -DIN= -DOUT= -DNAME= -P embed.cmake
file(READ ${IN} hex HEX)
string(LENGTH "${hex}" n)
math(EXPR bytes "${n} / 2")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," arr "${hex}")
string(REGEX REPLACE "(0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,)" "\\1\n" arr "${arr}")
get_filename_component(leaf ${IN} NAME)
file(WRITE ${OUT} "/* generated from ${leaf} by tools/embed.cmake (${NAME}) */\n#include <stddef.h>\nconst unsigned char ${NAME}[] = {\n${arr}\n};\nconst size_t ${NAME}_size = ${bytes};\n")
