# OkularInk: pens (used by the part and the shell) and the notes canvas (used by the shell)

add_library(okularinkbrush STATIC inkbrush.cpp notelink.cpp shapes.cpp)
set_target_properties(okularinkbrush PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(okularinkbrush PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(okularinkbrush PUBLIC Qt6::Core Qt6::Gui)

add_library(okularinkcanvas STATIC canvasdocument.cpp canvasview.cpp canvaspart.cpp markdown.cpp notedraft.cpp toolbararrow.cpp)
target_include_directories(okularinkcanvas PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_BINARY_DIR})
target_link_libraries(okularinkcanvas PUBLIC okularinkbrush Qt6::Widgets KF6::I18n KF6::Parts KF6::XmlGui KF6::WidgetsAddons)
if (Poppler_Qt6_FOUND)
    target_link_libraries(okularinkcanvas PRIVATE Poppler::Qt6)
    target_compile_definitions(okularinkcanvas PRIVATE OKULARINK_HAVE_POPPLER)
endif()

if (BUILD_TESTING)
    add_subdirectory(autotests)
endif()
