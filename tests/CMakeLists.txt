qt_add_executable(tst_core test_core.cpp)
target_link_libraries(tst_core PRIVATE pencil_core Qt6::Test Qt6::Gui Qt6::Core)
target_compile_features(tst_core PRIVATE cxx_std_23)
pencil_enable_warnings(tst_core)
add_test(NAME tst_core COMMAND tst_core)
set_tests_properties(tst_core PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

qt_add_executable(tst_settings test_settings.cpp
    ${CMAKE_SOURCE_DIR}/src/app/AppSettings.h
    ${CMAKE_SOURCE_DIR}/src/app/AppSettings.cpp
)
target_link_libraries(tst_settings PRIVATE pencil_core Qt6::Test Qt6::Core)
target_include_directories(tst_settings PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_features(tst_settings PRIVATE cxx_std_23)
pencil_enable_warnings(tst_settings)
add_test(NAME tst_settings COMMAND tst_settings)
set_tests_properties(tst_settings PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

qt_add_executable(tst_ui test_ui.cpp
    ${CMAKE_SOURCE_DIR}/src/app/PreviewFidelity.h
    ${CMAKE_SOURCE_DIR}/src/app/PreviewPane.h
    ${CMAKE_SOURCE_DIR}/src/app/PreviewPane.cpp
    ${CMAKE_SOURCE_DIR}/src/app/PreviewPane.ui
)
target_link_libraries(tst_ui PRIVATE pencil_core Qt6::Test Qt6::Widgets Qt6::Gui Qt6::Core)
target_include_directories(tst_ui PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_features(tst_ui PRIVATE cxx_std_23)
pencil_enable_warnings(tst_ui)
add_test(NAME tst_ui COMMAND tst_ui)
set_tests_properties(tst_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

qt_add_executable(tst_preview test_preview_controller.cpp
    ${CMAKE_SOURCE_DIR}/src/app/PreviewController.h
    ${CMAKE_SOURCE_DIR}/src/app/PreviewController.cpp
)
target_link_libraries(tst_preview PRIVATE pencil_core Qt6::Test Qt6::Concurrent Qt6::Gui Qt6::Core)
target_include_directories(tst_preview PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_features(tst_preview PRIVATE cxx_std_23)
pencil_enable_warnings(tst_preview)
add_test(NAME tst_preview COMMAND tst_preview)
set_tests_properties(tst_preview PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
