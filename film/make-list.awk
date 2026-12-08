# FFmpeg's archiving rule lists every object with echo, which fails beyond
# Windows' longest command line; make can write the list itself.
/^\t[$][(]Q[)]echo [$]\^ > [$]@[.]objs/ { print "\t$(file >$@.objs,$^)"; next }
{ print }
