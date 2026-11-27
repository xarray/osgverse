# osgVerse adapter for the optional VkSplat submodule at helpers/vksplat.
#
# The submodule stays unmodified upstream (Apache-2.0). This directory does NOT
# create a library: it only exports source/include/link information to the
# parent scope so that osgVerseModeling can compile the VkSplat backend directly
# when VERSE_WITH_VKSPLAT is ON. The osgVerse-specific bits are Eigen instead of
# glm, a neutral VkSplatDataset filled by modeling/GaussianTrainer instead of
# the upstream COLMAP loader, and the STB wrapper.
SET(VKSPLAT_UPSTREAM_DIR "${CMAKE_SOURCE_DIR}/helpers/vksplat/vksplat/src")
IF(NOT EXISTS "${VKSPLAT_UPSTREAM_DIR}/gs_renderer.h")
    MESSAGE(WARNING "[osgVerse] helpers/vksplat is not checked out; VkSplat trainer disabled.")
    SET(VERSE_WITH_VKSPLAT OFF PARENT_SCOPE)
    RETURN()
ENDIF()

FIND_PACKAGE(Vulkan QUIET)
IF(NOT Vulkan_FOUND)
    MESSAGE(WARNING "[osgVerse] Vulkan not found; VkSplat trainer disabled.")
    SET(VERSE_WITH_VKSPLAT OFF PARENT_SCOPE)
    RETURN()
ENDIF()

SET(ADAPTER_SOURCE_FILES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/gs_trainer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/knn.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/normalize.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/stb_image_impl.cpp)
SET(ADAPTER_INCLUDE_FILES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/gs_trainer.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/knn.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/normalize.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/stb_loader.h)
SET(UPSTREAM_SOURCE_FILES
    ${VKSPLAT_UPSTREAM_DIR}/buffer.cpp
    ${VKSPLAT_UPSTREAM_DIR}/gs_pipeline.cpp
    ${VKSPLAT_UPSTREAM_DIR}/gs_renderer.cpp
    ${VKSPLAT_UPSTREAM_DIR}/perf_timer.cpp
    ${VKSPLAT_UPSTREAM_DIR}/scheduler.cpp)
SET(UPSTREAM_INCLUDE_FILES
    ${VKSPLAT_UPSTREAM_DIR}/buffer.h
    ${VKSPLAT_UPSTREAM_DIR}/config.h
    ${VKSPLAT_UPSTREAM_DIR}/gs_pipeline.h
    ${VKSPLAT_UPSTREAM_DIR}/gs_renderer.h
    ${VKSPLAT_UPSTREAM_DIR}/perf_timer.h
    ${VKSPLAT_UPSTREAM_DIR}/scheduler.h)

# Consumed by modeling/CMakeLists.txt; no target is created here.
SET(VERSE_VKSPLAT_SOURCES ${ADAPTER_SOURCE_FILES} ${UPSTREAM_SOURCE_FILES} PARENT_SCOPE)
SET(VERSE_VKSPLAT_INCLUDE_DIRS
    ${CMAKE_CURRENT_SOURCE_DIR}/src ${VKSPLAT_UPSTREAM_DIR}
    ${VULKAN_INCLUDE_DIR} ${Vulkan_INCLUDE_DIRS} PARENT_SCOPE)
SET(VERSE_VKSPLAT_PRIVATE_INCLUDE_DIRS ${CMAKE_SOURCE_DIR}/3rdparty/stb PARENT_SCOPE)
# Imported targets created by find_package() in this subdirectory are not visible
# to the sibling modeling/ directory, so pass the resolved library path instead.
SET(VERSE_VKSPLAT_LIBRARIES ${Vulkan_LIBRARY} PARENT_SCOPE)

INSTALL(FILES ${ADAPTER_INCLUDE_FILES} ${UPSTREAM_INCLUDE_FILES}
        DESTINATION ${INSTALL_INCDIR}/osgVerse/vksplat COMPONENT libosgverse-dev)
INSTALL(FILES ${CMAKE_SOURCE_DIR}/helpers/vksplat/LICENSE
              ${CMAKE_SOURCE_DIR}/helpers/vksplat/CITATION.bib
        DESTINATION ${INSTALL_INCDIR}/osgVerse/vksplat COMPONENT libosgverse-dev)
