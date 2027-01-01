# Garmin input plugin: a shared library loaded at run time from
# plugins/input/. Replicates the user's activities from Garmin Connect,
# through Garmin's official Personal API, into the account's database, and
# serves them from there. Uses libcurl for HTTPS, stb for the archives' inflate.
LIB=openrider_input_garmin
PLUGIN_KIND=input
LIBS=openrider_provider openrider_sdk sqlite3 cjson curl stb
TESTS_CXX=garmin_test
.include "mk.lib.mk"
