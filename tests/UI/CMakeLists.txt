lattice_add_tests(UI DEVICE
    LIBRARIES Lattice::UI
    FILES
        ButtonTests.cpp
        DrawListTests.cpp
        DrawTextTests.cpp
        EditingWidgetsTests.cpp
        FontTests.cpp
        GlyphAtlasTests.cpp
        InterfaceTests.cpp
        LogViewTests.cpp
        PainterTests.cpp
        PanelTests.cpp
        PinnedTests.cpp
        RectTests.cpp
        RowPackerTests.cpp
        ScrollBarTests.cpp
        SplitterTests.cpp
        StackTests.cpp
        TextFieldTests.cpp
        TextTests.cpp
        TreeTests.cpp
        WidgetTests.cpp
)
target_compile_definitions(lattice_ui_tests PRIVATE LATTICE_ROBOTO="${PROJECT_SOURCE_DIR}/third_party/roboto/Roboto-Regular.ttf")
