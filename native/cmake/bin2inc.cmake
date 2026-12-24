# A file's bytes as a C initializer list (the settings menu's fonts). cmake -DIN=<file> -DOUT=<file.inc> -P bin2inc.cmake
file(READ "${IN}" hex HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," body "${hex}")
file(WRITE "${OUT}" "{${body}}\n")
