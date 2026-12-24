include(ECMAddTests)
ecm_add_test(inkbrushtest.cpp TEST_NAME inkbrushtest LINK_LIBRARIES Qt6::Test okularinkbrush)
ecm_add_test(canvastest.cpp TEST_NAME canvastest LINK_LIBRARIES Qt6::Test okularinkcanvas)
ecm_add_test(notelinktest.cpp TEST_NAME notelinktest LINK_LIBRARIES Qt6::Test okularinkcanvas)
