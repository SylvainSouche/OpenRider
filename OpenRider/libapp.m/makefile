# OpenRider application layer (MVC, no GUI): the model, its controller, the
# view models with their view controllers, and the intent dispatcher.
LIB=app
LIBS=core maptiles reproj
TESTS_CXX=app_controller_test view_controllers_test comparison_groups_test map_view_controller_test model_domains_test accounts_domain_test map_geometry_test credits_test
# credits_test reads the workspace's CREDITS.md.
CXXFLAGS+=-DOPENRIDER_CREDITS_FILE=\"${NATIVE_CURDIR}/../../CREDITS.md\"
.include "mk.lib.mk"
