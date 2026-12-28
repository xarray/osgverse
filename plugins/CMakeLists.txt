SET(CMAKE_SHARED_LIBRARY_PREFIX "")
IF(UNIX)
    SET(INSTALL_LIBDIR "lib/osgPlugins-${OSG_MAJOR_VERSION}.${OSG_MINOR_VERSION}.${OSG_PATCH_VERSION}")
ENDIF(UNIX)

# meshes
ADD_SUBDIRECTORY(osgdb_3dtiles)
ADD_SUBDIRECTORY(osgdb_fbx)
ADD_SUBDIRECTORY(osgdb_gltf)
ADD_SUBDIRECTORY(osgdb_unity)
ADD_SUBDIRECTORY(osgdb_usd)
ADD_SUBDIRECTORY(osgdb_mesh)
ADD_SUBDIRECTORY(osgdb_terrain)
ADD_SUBDIRECTORY(osgdb_tms)

# OGC web services (WMS / WMTS / OGC API), builds on top of osgdb_tms and TileCallback
ADD_SUBDIRECTORY(osgdb_ogc)

# BIM (IFC / NWC / NWD / NWF / RVT / DWG / DXF / DGN / SVF / CAD / Tekla / Archicad);
# needs helpers/bim_reader submodule,
# skipped automatically with a notice when the submodule was not cloned
ADD_SUBDIRECTORY(osgdb_bim)

# point clouds & 3DGS
ADD_SUBDIRECTORY(osgdb_3dgs)
ADD_SUBDIRECTORY(osgdb_colmap)
ADD_SUBDIRECTORY(osgdb_ept)
ADD_SUBDIRECTORY(osgdb_potree)
ADD_SUBDIRECTORY(osgdb_points)
ADD_SUBDIRECTORY(osgdb_vdb)

# vectors
IF(MSVC AND MSVC_VERSION LESS 1909)
    # Disable geojson & s57 plugins in VS2015
    MESSAGE("[osgVerse] Some plugins will be ignored under MSVC 2015.")
ELSE()
    ADD_SUBDIRECTORY(osgdb_geojson)
    ADD_SUBDIRECTORY(osgdb_kml)
    ADD_SUBDIRECTORY(osgdb_s57)
ENDIF()
ADD_SUBDIRECTORY(osgdb_gpkg)
ADD_SUBDIRECTORY(osgdb_mbtiles)
ADD_SUBDIRECTORY(osgdb_mvt)
ADD_SUBDIRECTORY(osgdb_mlt)
ADD_SUBDIRECTORY(osgdb_pmtiles)
ADD_SUBDIRECTORY(osgdb_osm)
ADD_SUBDIRECTORY(osgdb_shp)

# images
ADD_SUBDIRECTORY(osgdb_exr)
ADD_SUBDIRECTORY(osgdb_image)
ADD_SUBDIRECTORY(osgdb_ktx)
ADD_SUBDIRECTORY(osgdb_lottie)
ADD_SUBDIRECTORY(osgdb_netcdf)
ADD_SUBDIRECTORY(osgdb_raster)
ADD_SUBDIRECTORY(osgdb_tiff)
ADD_SUBDIRECTORY(osgdb_webp)

# video demuxer / muxer
ADD_SUBDIRECTORY(osgdb_ffmpeg)
ADD_SUBDIRECTORY(osgdb_mediastream)
ADD_SUBDIRECTORY(osgdb_video)

# video decoder / encoder
ADD_SUBDIRECTORY(osgdb_nvcodec)
ADD_SUBDIRECTORY(osgdb_mtcodec)
ADD_SUBDIRECTORY(osgdb_vacodec)

# vision devices
ADD_SUBDIRECTORY(osgdb_inudev)
ADD_SUBDIRECTORY(osgdb_onvif)
ADD_SUBDIRECTORY(osgdb_webcam)

# physics
ADD_SUBDIRECTORY(osgdb_bullet)

# database
ADD_SUBDIRECTORY(osgdb_leveldb)
ADD_SUBDIRECTORY(osgdb_mongodb)
ADD_SUBDIRECTORY(osgdb_odbc)

# misc
ADD_SUBDIRECTORY(osgdb_web)
ADD_SUBDIRECTORY(osgdb_verse)
ADD_SUBDIRECTORY(osgdb_ros)
ADD_SUBDIRECTORY(osgdb_iot)
ADD_SUBDIRECTORY(osgdb_pbrlayout)
