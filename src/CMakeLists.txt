# SPDX-License-Identifier: BSD-3-Clause
# SPDX-FileCopyrightText: 2021 Mathis Brüchert <mbb-mail@gmx.de>

add_library(marknote_static STATIC)
# The app's function names stay in the installed program (with ENABLE_EXPORTS
# below), so that a hang report can name them (docs/hangs.md).
set_target_properties(marknote_static PROPERTIES CXX_VISIBILITY_PRESET default)

qt_policy(SET QTP0004 NEW)

option(USE_UNITY_CMAKE_SUPPORT "Use UNITY CMake support" OFF)

if(USE_UNITY_CMAKE_SUPPORT)
    message(STATUS "UNITY CMake support is enabled")
    set_target_properties(marknote_static PROPERTIES UNITY_BUILD ON)
endif()

target_compile_options(marknote_static PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/bigobj>
)

target_include_directories(marknote_static PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/notemetadata
    ${CMAKE_CURRENT_SOURCE_DIR}/mdoptions
    ${CMAKE_CURRENT_SOURCE_DIR}/mdtreemodel
    ${CMAKE_CURRENT_SOURCE_DIR}/commands
    ${CMAKE_CURRENT_SOURCE_DIR}/mdinlineparser
    ${CMAKE_CURRENT_SOURCE_DIR}/mermaid
    ${CMAKE_CURRENT_SOURCE_DIR}/math
    ${CMAKE_CURRENT_SOURCE_DIR}/sync
    ${CMAKE_CURRENT_SOURCE_DIR}/crypto
    ${CMAKE_CURRENT_SOURCE_DIR}/gdocs
)

set_source_files_properties(qml/EditorActions.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set_source_files_properties(qml/FilterState.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

ecm_add_qml_module(marknote_static
    URI org.kde.marknote
    GENERATE_PLUGIN_SOURCE
    QML_FILES
        qml/Main.qml
        qml/MainEditor.qml
        qml/NotesPage.qml
        qml/AppActions.qml
        qml/AppActionItem.qml
        qml/AppMenuBar.qml
        qml/ReviewPanel.qml
        qml/FilterState.qml
        qml/TagChip.qml
        qml/IconPickerDialog.qml
        qml/TagEditorDialog.qml
        qml/VersionHistoryDialog.qml
        qml/GoogleDocShareDialog.qml
        qml/NoteMetaStrip.qml
        qml/NotebookSyncDialog.qml
        qml/SyncStatusButton.qml
        qml/NoteInlineStatusBar.qml
        qml/NoteLinkDialog.qml
        qml/NoteMetadataDialog.qml
        qml/WelcomePage.qml
        # Notebook
        qml/NotebookContextMenu.qml
        qml/NotebookDelegate.qml
        qml/NotebookDeleteAction.qml
        qml/NotebookMetadataDialog.qml
        qml/NotebookDeleteDialog.qml
        qml/UnlockForm.qml
        qml/UnlockNotebookDialog.qml
        qml/EncryptNotebookDialog.qml
        qml/VaultPasswordDialog.qml
        qml/RecoveryKeyDialog.qml
        qml/ImportMaildirDialog.qml
        # Editor
        qml/EditPage.qml
        qml/RichEditPage.qml
        qml/RawEditPage.qml
        qml/LinkDialog.qml
        qml/TableDialog.qml
        qml/SketchDialog.qml
        qml/TextFieldContextMenu.qml
        qml/TocDrawer.qml
        qml/NoteStyleMenu.qml
        # Components
        qml/components/EmojierPopup.qml
        qml/components/SlashMenuPopup.qml
        qml/components/PageChipLayer.qml
        qml/components/InlineMarkdownView.qml
        qml/components/NearbyRows.qml
        qml/components/NearbyRow.qml
        qml/components/TaskCheckBox.qml
        # Native menu
        qml/NativeHelpMenu.qml
        qml/NativeWindowMenu.qml
        qml/NativeFileMenu.qml
        qml/NativeEditMenu.qml
        qml/GlobalMenuBar.qml
        # Block Editor
        qml/EditorActions.qml
        qml/BlockContextMenu.qml
        qml/BlockMenuItem.qml
        qml/ColorMenu.qml
        qml/ColorSwatch.qml
        qml/HiddenSyntax.qml
        qml/BlockPicture.qml
        qml/QuickOpenDialog.qml
        qml/BlockView.qml
        qml/BlockTemplate.qml
        qml/BlockChooser.qml
        qml/BlockHeading.qml
        qml/BlockParagraph.qml
        qml/BlockQuote.qml
        qml/BlockList.qml
        qml/BlockListItem.qml
        qml/BlockHorizontalLine.qml
        qml/BlockCode.qml
        qml/BlockTable.qml
        qml/BlockText.qml
        qml/DragOutOfText.qml
        qml/SpellUnderlines.qml
        qml/BlockTableCell.qml
        qml/BlockTodo.qml
        qml/BlockDatabase.qml
        qml/BlockAction.qml
        qml/ActionDialog.qml
        qml/ActionDestinationPopup.qml
        qml/BlockAttachment.qml
        qml/TodoDueDialog.qml
    SOURCES
        documenthandler.cpp documenthandler.h
        rich_documenthandler.cpp rich_documenthandler.h
        raw_documenthandler.cpp raw_documenthandler.h
        notesmodel.cpp notesmodel.h
        notebooksmodel.cpp notebooksmodel.h
        navigationcontroller.cpp navigationcontroller.h
        application.cpp application.h
        colorschemer.cpp colorschemer.h
        maildirimport.cpp maildirimport.h
        sketchhistory.cpp sketchhistory.h
        tocmodel.cpp tocmodel.h
        emojiermodel.h emojiermodel.cpp
        emojierproxymodel.h emojierproxymodel.cpp
        emoji.h emoji.cpp emoji.qrc
        pagelinks.h pagelinks.cpp
        commandbarhelper.cpp commandbarhelper.h
        mermaid/mermaidrenderer.h
        mermaid/jsenginemermaidrenderer.h mermaid/jsenginemermaidrenderer.cpp
        mermaid/mermaidcssflattener.h mermaid/mermaidcssflattener.cpp
        mermaid/mermaidsvgcache.h mermaid/mermaidsvgcache.cpp
        mermaid/mermaidimageprovider.h mermaid/mermaidimageprovider.cpp
        mermaid/mermaidhelper.h mermaid/mermaidhelper.cpp
        mermaid/pele.qrc
        math/mathrenderer.h math/mathrenderer.cpp
        math/mathhelper.h math/mathhelper.cpp
        math/math.qrc
        asyncdocbuilder/asyncdocbuilder.h asyncdocbuilder/asyncdocbuilder.cpp
        notemetadata/frontmatter.h notemetadata/frontmatter.cpp
        notemetadata/notemetadata.h notemetadata/notemetadata.cpp
        notemetadata/notebooktags.h notemetadata/notebooktags.cpp
        notemetadata/imagelinks.h notemetadata/imagelinks.cpp
        crypto/vaultcrypto.h crypto/vaultcrypto.cpp
        crypto/vaults.h crypto/vaults.cpp
        sync/remotebackend.h
        sync/syncengine.h sync/syncengine.cpp
        sync/textmerge.h sync/textmerge.cpp
        notehistory.h notehistory.cpp
        notehistorymodel.h notehistorymodel.cpp
        sync/localfolderbackend.h sync/localfolderbackend.cpp
        sync/googledrivebackend.h sync/googledrivebackend.cpp
        sync/tokenstore.h sync/tokenstore.cpp
        sync/googleauth.h sync/googleauth.cpp
        sync/syncmanager.h sync/syncmanager.cpp
        mdoptions/mdoptions.h
        mdtreemodel/treeitem.h mdtreemodel/treeitem.cpp
        mdtreemodel/mdtreemodel.h mdtreemodel/mdtreemodel.cpp
        mdtreemodel/mddatagenerator.h mdtreemodel/mddatagenerator.cpp
        mdinlineparser/mdinlineparser.h mdinlineparser/mdinlineparser.cpp
        commands/commandmanager.h commands/commandmanager.cpp
        commands/mergewithpreviousblock.h commands/mergewithpreviousblock.cpp
        commands/edittext.h commands/edittext.cpp
        commands/edittodo.h commands/edittodo.cpp
        commands/replaceblocks.h commands/replaceblocks.cpp
        typeahead.h typeahead.cpp
        hangrecorder.h hangrecorder.cpp
        todoblock.h todoblock.cpp
        todomodel.h todomodel.cpp
        actionblock.h actionblock.cpp
        actionnotes.h actionnotes.cpp
        actionflow.h actionflow.cpp
        actionqml.h actionqml.cpp
        databaseblock.h databaseblock.cpp
        calloutblock.h calloutblock.cpp
        commands/callouts.h commands/callouts.cpp
        reviewblock.h reviewblock.cpp
        joinlines.h joinlines.cpp
        words.h words.cpp
        colors.h colors.cpp
        styles.h styles.cpp
        colorhelper.h colorhelper.cpp
        turninto.h turninto.cpp
        quickopen.h quickopen.cpp
        noteimage.h noteimage.cpp
        wordcounter.h wordcounter.cpp
        quickopenhelper.h quickopenhelper.cpp
        reviewhighlighter.h reviewhighlighter.cpp
        linespacing.h linespacing.cpp
        nestedview.h
        spellcheck.h spellcheck.cpp
        gdocs/gdocsdiff.h gdocs/gdocsdiff.cpp
        gdocs/gdocsproject.h gdocs/gdocsproject.cpp
        gdocs/gdocsdoc.h gdocs/gdocsdoc.cpp
        gdocs/gdocsapi.h gdocs/gdocsapi.cpp
        gdocs/gdocsfake.h gdocs/gdocsfake.cpp
        gdocs/gdocspictures.h gdocs/gdocspictures.cpp
        gdocs/gdocspicturefiles.h gdocs/gdocspicturefiles.cpp
        gdocs/gdocssync.h gdocs/gdocssync.cpp
        gdocs/gdocslink.h gdocs/gdocslink.cpp
        attachments.h attachments.cpp
        csv.h csv.cpp
        commands/editcelltext.h commands/editcelltext.cpp
        commands/editcode.h commands/editcode.cpp
        commands/parseblock.h commands/parseblock.cpp
        commands/splitblock.h commands/splitblock.cpp
        commands/splitlistitem.h commands/splitlistitem.cpp
        commands/deindentlistitem.h commands/deindentlistitem.cpp
        commands/indentlistitem.h commands/indentlistitem.cpp
        commands/removeblockquote.h commands/removeblockquote.cpp
        commands/removefromlist.h commands/removefromlist.cpp
        commands/moveoutsideblockquote.h commands/moveoutsideblockquote.cpp
        commands/transformtoblockquote.h commands/transformtoblockquote.cpp
        commands/transformtolist.h commands/transformtolist.cpp
        commands/transformtochecklist.h commands/transformtochecklist.cpp
        commands/togglecheckboxcommand.h commands/togglecheckboxcommand.cpp
        commands/toggletaskitem.h commands/toggletaskitem.cpp
        commands/changelisttypecommand.h commands/changelisttypecommand.cpp
        commands/moveblockcommand.h commands/moveblockcommand.cpp
        commands/splitcode.h commands/splitcode.cpp
        commands/insertitems.h commands/insertitems.cpp
        commands/insertparagraphbelow.h commands/insertparagraphbelow.cpp
        commands/insertrowintablecommand.h commands/insertrowintablecommand.cpp
        commands/insertcolumnintablecommand.h commands/insertcolumnintablecommand.cpp
        commands/removerowfromtablecommand.h commands/removerowfromtablecommand.cpp
        commands/removecolumnfromtablecommand.h commands/removecolumnfromtablecommand.cpp
        commands/removeblockscommand.h commands/removeblockscommand.cpp
)

kconfig_target_kcfg_file(marknote_static
    FILE marknotesettings.kcfg
    CLASS_NAME Config
    MUTATORS
    GENERATE_PROPERTIES
    GENERATE_MOC
    DEFAULT_VALUE_GETTERS
    PARENT_IN_CONSTRUCTOR
    QML_REGISTRATION
    SINGLETON
)

add_subdirectory(settings)

target_link_libraries(marknote_static
    PUBLIC
        Qt::Network
        Qt::NetworkAuth
        Qt::Core
        Qt::Gui
        Qt::Qml
        Qt::Quick
        Qt::QuickControls2
        Qt::Svg
	md4qt::md4qt
        KF6::I18n
        KF6::ConfigCore
        KF6::ConfigGui
        KF6::CoreAddons
        KF6::IconThemes
        KF6::ColorScheme
        KF6::Mime
        KF6::ItemModels
        KF6::SonnetCore
        KirigamiApp
        KirigamiAddonsStatefulApp
        settingsplugin
)

option(USE_PRECOMPILED_HEADERS "Use precompiled headers" OFF)

if(USE_PRECOMPILED_HEADERS)
    message(STATUS "PCH is enabled")
    target_precompile_headers(marknote_static PRIVATE
        <QObject>
        <QQmlEngine>
        <QQuickItem>
        <QAbstractListModel>
        <QString>
        <QList>
        <QUrl>
        <KLocalizedString>
        <QVariant>
        <QDateTime>
        <QPointer>
        <QHash>
        <QTextDocument>
        <QTextCursor>
        <QTextTableCell>
        <QTextBlock>
        <QQuickTextDocument>
    )
endif()

if (TARGET KF6::I18nQml)
    target_link_libraries(marknote_static PUBLIC KF6::I18nQml)
endif()

if (WITH_KRUNNER)
    target_sources(marknote_static PRIVATE runner.cpp runner.h)
    target_link_libraries(marknote_static
        PUBLIC
            Qt6::DBus
            KF6::WindowSystem
    )
    target_compile_definitions(marknote_static PUBLIC HAVE_KRUNNER)
endif()

if (TARGET Qt6::DBus AND NOT ANDROID)
    target_link_libraries(marknote_static PUBLIC Qt6::DBus)
    target_compile_definitions(marknote_static PUBLIC HAVE_QTDBUS)
endif()

# Encrypted notebooks (docs/encryption.md).
target_link_libraries(marknote_static PUBLIC PkgConfig::SODIUM)

if (TARGET PkgConfig::LIBSECRET)
    target_link_libraries(marknote_static PUBLIC PkgConfig::LIBSECRET)
    target_compile_definitions(marknote_static PUBLIC HAVE_LIBSECRET)
endif()

if (TARGET KF6::Wallet)
    target_link_libraries(marknote_static PUBLIC KF6::Wallet)
    target_compile_definitions(marknote_static PUBLIC HAVE_KWALLET)
endif()

# Optional OAuth client baked in at build time, for private local builds only.
# Never set this in CI for a public repository: anyone can download the
# artifacts and read the client out of the binary.
set(MARKNOTE_GOOGLE_CLIENT_ID "" CACHE STRING "Google OAuth client ID for Drive sync")
set(MARKNOTE_GOOGLE_CLIENT_SECRET "" CACHE STRING "Google OAuth client secret (installed-app clients are not confidential)")
if (MARKNOTE_GOOGLE_CLIENT_ID)
    set_property(SOURCE sync/syncmanager.cpp APPEND PROPERTY COMPILE_DEFINITIONS
        MARKNOTE_GOOGLE_CLIENT_ID="${MARKNOTE_GOOGLE_CLIENT_ID}"
        MARKNOTE_GOOGLE_CLIENT_SECRET="${MARKNOTE_GOOGLE_CLIENT_SECRET}")
endif()

if (TARGET md4c::md4c-html)
    target_link_libraries(marknote_static PUBLIC md4c::md4c-html)
endif()

add_executable(marknote main.cpp)

target_link_libraries(marknote
    PRIVATE
        marknote_static
        marknote_staticplugin
)

if (NOT ANDROID)
    target_link_libraries(marknote PRIVATE Qt::Widgets)
endif()

# Icons
file(GLOB ICONS_SRCS "${CMAKE_CURRENT_SOURCE_DIR}/../icons/*-apps-org.kde.marknote.png")
ecm_add_app_icon(marknote ICONS
    "${CMAKE_CURRENT_SOURCE_DIR}/../icons/sc-apps-org.kde.marknote.svg"
    ${ICONS_SRCS}
)

# Platform Specific
if (APPLE)
    set_target_properties(marknote PROPERTIES
        MACOSX_BUNDLE_DISPLAY_NAME "Marknote"
        MACOSX_BUNDLE_BUNDLE_NAME "Marknote"
        MACOSX_BUNDLE_LONG_VERSION_STRING "Marknote ${RELEASE_SERVICE_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${RELEASE_SERVICE_VERSION_MAJOR}.${RELEASE_SERVICE_VERSION_MINOR}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${RELEASE_SERVICE_VERSION}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "org.kde.marknote"
        MACOSX_BUNDLE_COPYRIGHT "2002-2024 The Marknote Developers")
endif()

if (WITH_KCRASH)
   target_link_libraries(marknote PRIVATE KF6::Crash)
    target_compile_definitions(marknote_static PUBLIC HAVE_KCRASH)
endif()

if (BUILD_TESTING)
    add_subdirectory(autotests)
endif()

set_target_properties(marknote PROPERTIES ENABLE_EXPORTS ON)
install(TARGETS marknote ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
install(FILES marknotesettings.kcfg DESTINATION ${KDE_INSTALL_KCFGDIR})
