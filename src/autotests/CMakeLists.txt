# SPDX-License-Identifier: BSD-3-Clause
# SPDX-FileCopyrightText: 2024 Carl Schwan <carl@carlschwan.eu>

add_definitions(-DDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata" )

ecm_add_test(navigationcontrollertest.cpp
    TEST_NAME navigationcontroller
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

ecm_add_test(notebooksmodeltest.cpp
    TEST_NAME notebooksmodel
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)


ecm_add_test(maildirimporttest.cpp
    TEST_NAME maildirimporttest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

ecm_add_test(richdocumenthandlertest.cpp
    TEST_NAME richdocumenthandlertest
    LINK_LIBRARIES marknote_static Qt::Test Qt::Quick
    NAME_PREFIX "marknote-"
)

ecm_add_test(mermaidtest.cpp
    TEST_NAME mermaidtest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

ecm_add_test(frontmattertest.cpp
    TEST_NAME frontmattertest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

ecm_add_test(syncenginetest.cpp
    TEST_NAME syncenginetest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

ecm_add_test(notehistorytest.cpp
    TEST_NAME notehistorytest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

ecm_add_test(syncactivitytest.cpp
    TEST_NAME syncactivitytest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

# The Drive backend is tested against a local fake of the Drive API.
find_package(Qt6 ${QT_MIN_VERSION} QUIET COMPONENTS HttpServer)
if(TARGET Qt6::HttpServer)
    ecm_add_test(googledrivetest.cpp
        TEST_NAME googledrivetest
        LINK_LIBRARIES marknote_static Qt::Test Qt6::HttpServer
        NAME_PREFIX "marknote-"
    )
    ecm_add_test(googleauthtest.cpp
        TEST_NAME googleauthtest
        LINK_LIBRARIES marknote_static Qt::Test Qt6::HttpServer
        NAME_PREFIX "marknote-"
    )
endif()

ecm_add_test(imagepathstest.cpp
    TEST_NAME imagepathstest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

ecm_add_test(tokenstoretest.cpp
    TEST_NAME tokenstoretest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

ecm_add_test(cryptotest.cpp
    TEST_NAME cryptotest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

ecm_add_test(vaultstest.cpp
    TEST_NAME vaultstest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

ecm_add_test(ordertest.cpp
    TEST_NAME ordertest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

ecm_add_test(todotest.cpp
    TEST_NAME todotest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)
target_compile_definitions(todotest PRIVATE TODO_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/data/todo.json")

ecm_add_test(actiontest.cpp
    TEST_NAME actiontest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)
target_compile_definitions(actiontest PRIVATE ACTION_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/data/action.json")

ecm_add_test(csvtest.cpp
    TEST_NAME csvtest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)
target_compile_definitions(csvtest PRIVATE CSV_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/data/csv.json")

ecm_add_test(databasetest.cpp
    TEST_NAME databasetest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)
target_compile_definitions(databasetest PRIVATE DATABASE_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/data/database.json")

ecm_add_test(reviewtest.cpp
    TEST_NAME reviewtest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)
target_compile_definitions(reviewtest PRIVATE REVIEW_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/data/review.json"
    REVIEW_EDITS="${CMAKE_CURRENT_SOURCE_DIR}/data/review-edits.json")

ecm_add_test(listtest.cpp
    TEST_NAME listtest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

target_compile_definitions(listtest PRIVATE JOINLINES_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/data/joinlines.json" WORDS_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/data/words.json" RULES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")

ecm_add_test(gdocstest.cpp
    TEST_NAME gdocstest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)
target_compile_definitions(gdocstest PRIVATE GDOCS_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/data/gdocs.json")

# Skips itself without the credentials of a test account (docs/gdocs.md).
ecm_add_test(gdocslivetest.cpp
    TEST_NAME gdocslivetest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)
target_compile_definitions(gdocslivetest PRIVATE GDOCS_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/data/gdocs.json")

ecm_add_test(gdocslinktest.cpp
    TEST_NAME gdocslinktest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

ecm_add_test(mathtest.cpp
    TEST_NAME mathtest
    LINK_LIBRARIES marknote_static Qt::Test Qt::Quick Qt::Svg
    NAME_PREFIX "marknote-"
)

ecm_add_test(linespacingtest.cpp
    TEST_NAME linespacingtest
    LINK_LIBRARIES marknote_static Qt::Test Qt::Quick
    NAME_PREFIX "marknote-"
)

ecm_add_test(typeaheadtest.cpp
    TEST_NAME typeaheadtest
    LINK_LIBRARIES marknote_static Qt::Test Qt::Quick
    NAME_PREFIX "marknote-"
)

ecm_add_test(hangrecordertest.cpp
    TEST_NAME hangrecordertest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

ecm_add_test(attachmenttest.cpp
    TEST_NAME attachmenttest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

ecm_add_test(subpagestest.cpp
    TEST_NAME subpagestest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

ecm_add_test(pagelinkstest.cpp
    TEST_NAME pagelinkstest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

ecm_add_test(emojitest.cpp
    TEST_NAME emojitest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

ecm_add_test(notesmodeltest.cpp
    TEST_NAME notesmodeltest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)

ecm_add_test(todomodeltest.cpp
    TEST_NAME todomodeltest
    LINK_LIBRARIES marknote_static Qt::Test Qt::Quick
    NAME_PREFIX "marknote-"
)

ecm_add_test(callouttest.cpp
    TEST_NAME callouttest
    LINK_LIBRARIES marknote_static Qt::Test
    NAME_PREFIX "marknote-"
)
target_compile_definitions(callouttest PRIVATE CALLOUT_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/data/callouts.json")

ecm_add_test(editortest.cpp
    TEST_NAME editortest
    LINK_LIBRARIES marknote_static marknote_staticplugin Qt::Test Qt::Quick Qt::QuickTest Qt::QuickControls2 Qt::Widgets
    NAME_PREFIX "marknote-"
)
