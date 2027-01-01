# OpenRider provider library: what the input plugins that keep a store of
# their own share -- a thin layer over SQLite, the store itself (the user's
# edits, the outings gone from the provider, where a sync got to, the
# plugin's own tables) and its side of the input ABI. Static, like the SDK, so
# that a plugin depends at run time on no application library; apart from it
# because it does I/O. Public headers: include/openrider/provider/.
LIB=openrider_provider
LIB_SHARED=NO
LIBS=openrider_sdk sqlite3 cjson
TESTS_CXX=provider_store_test
.include "mk.lib.mk"
