cmake_minimum_required(VERSION 3.16)
project(GenerationChecks LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
find_package(Qt6 REQUIRED COMPONENTS Widgets Multimedia MultimediaWidgets Network)
include("${REPO}/common.cmake")
setup_qcoro(COMPONENTS Core)
include("${REPO}/../common/aicli/aicli.cmake")
include("${REPO}/../common/gui/progress/progress.cmake")
include("${REPO}/../common/workingdirectory/workingdirectory.cmake")
include("${REPO}/gui/gui.cmake")
include("${REPO}/model/model.cmake")
add_executable(generation_checks generation_checks.cpp research_checks.cpp story_template_checks.cpp world3d_checks.cpp ${GUI_FILES} ${MODEL_FILES}
    ${AICLI_FILES} ${PROGRESS_DIALOG_FILES} ${WORKING_DIR_FILES})
target_include_directories(generation_checks PRIVATE "${REPO}"
    "${REPO}/../common/aicli" "${REPO}/../common/gui/progress")
target_compile_definitions(generation_checks PRIVATE
    SOCIAL_STATS_SCRIPT_DIR="${REPO}/model/accounts"
    IMAGE_GEN_SCRIPT_DIR="${REPO}/model/imagegen"
    VIDEO_GEN_SCRIPT_DIR="${REPO}/model/videogen"
    WORLD3D_SCRIPT_DIR="${REPO}/model/world3d"
    STORY_TEMPLATES_SCRIPT_DIR="${REPO}/model/storytemplates")
target_link_libraries(generation_checks PRIVATE Qt6::Widgets Qt6::Multimedia
    Qt6::MultimediaWidgets Qt6::Network QCoro::Core)
enable_testing()
add_test(NAME generation_checks COMMAND generation_checks)
add_test(NAME wardrobe_review_handoff COMMAND generation_checks --wardrobe-review-handoff)
add_test(NAME overnight_story COMMAND generation_checks --overnight-story)
add_test(NAME flow_recovery COMMAND python3 -m unittest -q test_flow_worker test_story_dialogue test_quota_reset_parser
    WORKING_DIRECTORY "${REPO}/model/videogen")
add_test(NAME story_template COMMAND generation_checks --story-template)
add_test(NAME world3d COMMAND generation_checks --world3d)
set_tests_properties(generation_checks wardrobe_review_handoff overnight_story story_template world3d PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
add_test(NAME story_lab COMMAND python3 "${CMAKE_CURRENT_LIST_DIR}/story_lab_checks.py")
add_test(NAME tiktok_shortdrama COMMAND python3 -m unittest -q test_fetch_tiktok_shortdrama
    WORKING_DIRECTORY "${REPO}/model/storytemplates")

# Optional, read-only exporter for world3d_samples.py. No publishing or app startup.
add_executable(world3d_samples EXCLUDE_FROM_ALL world3d_samples.cpp
    "${REPO}/model/world3d/World3dStage.cpp" "${REPO}/model/world3d/World3dSchemas.cpp"
    "${REPO}/model/storytelling/DramaDirection.cpp")
target_include_directories(world3d_samples PRIVATE "${REPO}")
target_link_libraries(world3d_samples PRIVATE Qt6::Widgets QCoro::Core)
