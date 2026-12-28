CONFIGURE_FILE(leveldb/port/port_config.h.in "${CMAKE_BINARY_DIR}/3rdparty/leveldb/port/port_config.h")
SET(LEVELDB_SOURCE_FILES
    leveldb/db/builder.cc leveldb/db/builder.h leveldb/db/c.cc
    leveldb/db/db_impl.cc leveldb/db/db_impl.h leveldb/db/db_iter.cc leveldb/db/db_iter.h
    leveldb/db/dbformat.cc leveldb/db/dbformat.h leveldb/db/dumpfile.cc
    leveldb/db/filename.cc leveldb/db/filename.h leveldb/db/log_format.h
    leveldb/db/log_reader.cc leveldb/db/log_reader.h leveldb/db/log_writer.cc leveldb/db/log_writer.h
    leveldb/db/memtable.cc leveldb/db/memtable.h leveldb/db/repair.cc
    leveldb/db/skiplist.h leveldb/db/snapshot.h leveldb/db/table_cache.cc leveldb/db/table_cache.h
    leveldb/db/version_edit.cc leveldb/db/version_edit.h leveldb/db/version_set.cc leveldb/db/version_set.h
    leveldb/db/write_batch_internal.h leveldb/db/write_batch.cc
    leveldb/port/port_stdcxx.h leveldb/port/port.h leveldb/port/thread_annotations.h
    leveldb/table/block_builder.cc leveldb/table/block_builder.h
    leveldb/table/block.cc leveldb/table/block.h leveldb/table/filter_block.cc leveldb/table/filter_block.h
    leveldb/table/format.cc leveldb/table/format.h leveldb/table/iterator_wrapper.h leveldb/table/iterator.cc
    leveldb/table/merger.cc leveldb/table/merger.h leveldb/table/table_builder.cc leveldb/table/table.cc
    leveldb/table/two_level_iterator.cc leveldb/table/two_level_iterator.h leveldb/util/coding.cc
    leveldb/util/arena.cc leveldb/util/arena.h leveldb/util/bloom.cc leveldb/util/cache.cc
    leveldb/util/coding.h leveldb/util/comparator.cc leveldb/util/crc32c.cc leveldb/util/crc32c.h
    leveldb/util/env.cc leveldb/util/filter_policy.cc leveldb/util/hash.cc leveldb/util/hash.h
    leveldb/util/logging.cc leveldb/util/logging.h leveldb/util/mutexlock.h leveldb/util/no_destructor.h
    leveldb/util/options.cc leveldb/util/random.h leveldb/util/status.cc
    leveldb/helpers/memenv/memenv.cc leveldb/helpers/memenv/memenv.h
)
IF(WIN32)
    SET(LEVELDB_SOURCE_FILES ${LEVELDB_SOURCE_FILES} leveldb/util/env_windows.cc leveldb/util/windows_logger.h)
ELSE(WIN32)
    SET(LEVELDB_SOURCE_FILES ${LEVELDB_SOURCE_FILES} leveldb/util/env_posix.cc leveldb/util/posix_logger.h)
ENDIF(WIN32)

SET(ApproxMVBB_VERSION_MAJOR 3)
SET(ApproxMVBB_VERSION_MINOR 1)
SET(ApproxMVBB_VERSION_PATCH 2)
SET(ApproxMVBB_FORCE_MSGLOG_LEVEL 0)
CONFIGURE_FILE(ApproxMVBB/GeometryPredicates/Config.hpp.in.cmake
               "${CMAKE_BINARY_DIR}/3rdparty/ApproxMVBB/GeometryPredicates/Config.hpp")
CONFIGURE_FILE(ApproxMVBB/Config/Config.hpp.in.cmake
               "${CMAKE_BINARY_DIR}/3rdparty/ApproxMVBB/Config/Config.hpp")
SET(APPROXMVBB_SOURCE_FILES
    ApproxMVBB/AABB.cpp ApproxMVBB/AABB.hpp ApproxMVBB/AngleFunctions.hpp
    ApproxMVBB/ComputeApproxMVBB.hpp ApproxMVBB/ContainerFunctions.hpp
    ApproxMVBB/ConvexHull2D.cpp ApproxMVBB/ConvexHull2D.hpp
    ApproxMVBB/GreatestCommonDivisor.hpp ApproxMVBB/KdTree.hpp
    ApproxMVBB/KdTreeXml.hpp ApproxMVBB/MakeCoordinateSystem.hpp
    ApproxMVBB/MinAreaRectangle.cpp ApproxMVBB/MinAreaRectangle.hpp
    ApproxMVBB/OOBB.cpp ApproxMVBB/OOBB.hpp ApproxMVBB/PointFunctions.hpp
    ApproxMVBB/ProjectedPointSet.cpp ApproxMVBB/ProjectedPointSet.hpp
    ApproxMVBB/RandomGenerators.cpp ApproxMVBB/RandomGenerators.hpp
    ApproxMVBB/Common/AssertionDebug.hpp ApproxMVBB/Common/ContainerTag.hpp
    ApproxMVBB/Common/CPUTimer.hpp ApproxMVBB/Common/CygwinPatch.hpp
    ApproxMVBB/Common/Exception.hpp ApproxMVBB/Common/FloatingPointComparision.hpp
    ApproxMVBB/Common/LogDefines.hpp ApproxMVBB/Common/MyContainerTypeDefs.hpp
    ApproxMVBB/Common/MyMatrixTypeDefs.cpp ApproxMVBB/Common/MyMatrixTypeDefs.hpp
    ApproxMVBB/Common/Platform.hpp ApproxMVBB/Common/SfinaeMacros.hpp
    ApproxMVBB/Common/StaticAssert.hpp ApproxMVBB/Common/TypeDefs.hpp
    ApproxMVBB/Common/TypeDefsPoints.hpp ApproxMVBB/Diameter/alloc.cpp
    ApproxMVBB/Diameter/EstimateDiameter.cpp ApproxMVBB/Diameter/rand.cpp ApproxMVBB/Diameter/util.cpp
    ApproxMVBB/GeometryPredicates/Predicates.cpp ApproxMVBB/GeometryPredicates/PredicatesInit.cpp
)

SET(NORMALMAP_SOURCE_FILES
    normalmap/boxblur.cpp normalmap/boxblur.h
    normalmap/gaussianblur.cpp normalmap/gaussianblur.h
    normalmap/intensitymap.cpp normalmap/intensitymap.h
    normalmap/normalmapgenerator.cpp normalmap/normalmapgenerator.h
    normalmap/specularmapgenerator.cpp normalmap/specularmapgenerator.h
    normalmap/ssaogenerator.cpp normalmap/ssaogenerator.h
)

SET(LASZIP_SOURCE_FILES
    laszip/arithmeticdecoder.cpp laszip/arithmeticencoder.cpp
    laszip/arithmeticmodel.cpp laszip/integercompressor.cpp
    laszip/lasindex.cpp laszip/lasinterval.cpp laszip/lasquadtree.cpp
    laszip/lasreaditemcompressed_v1.cpp laszip/lasreaditemcompressed_v2.cpp
    laszip/lasreaditemcompressed_v3.cpp laszip/lasreaditemcompressed_v4.cpp
    laszip/laswriteitemcompressed_v1.cpp laszip/laswriteitemcompressed_v2.cpp
    laszip/laswriteitemcompressed_v3.cpp laszip/laswriteitemcompressed_v4.cpp
    laszip/lasreadpoint.cpp laszip/laswritepoint.cpp laszip/mydefs.cpp
    laszip/laszip.cpp laszip/laszip_dll.cpp
)

SET(OZZ_SOURCE_FILES
    ozz/base/memory/allocator.cc ozz/base/platform.cc ozz/base/log.cc
    ozz/base/containers/string_archive.cc ozz/base/io/archive.cc ozz/base/io/stream.cc
    ozz/base/maths/box.cc ozz/base/maths/simd_math.cc ozz/base/maths/math_archive.cc
    ozz/base/maths/soa_math_archive.cc ozz/base/maths/simd_math_archive.cc
    ozz/base/encode/group_varint.cc ozz/geometry/runtime/skinning_job.cc
    ozz/animation/runtime/animation.cc ozz/animation/runtime/animation_keyframe.h
    ozz/animation/runtime/animation_utils.cc ozz/animation/runtime/blending_job.cc
    ozz/animation/runtime/ik_aim_job.cc ozz/animation/runtime/ik_two_bone_job.cc
    ozz/animation/runtime/local_to_model_job.cc ozz/animation/runtime/sampling_job.cc
    ozz/animation/runtime/skeleton.cc ozz/animation/runtime/skeleton_utils.cc
    ozz/animation/runtime/track.cc ozz/animation/runtime/track_sampling_job.cc
    ozz/animation/runtime/track_triggering_job.cc ozz/animation/runtime/motion_blending_job.cc
    ozz/options/options.cc ozz/mesh.cc
)

SET(PMP_MCUT_SOURCE_FILES
    pmp/bounding_box.h pmp/exceptions.h pmp/mat_vec.h pmp/memory_usage.h
    pmp/properties.h pmp/stop_watch.h pmp/types.h pmp/surface_mesh.cpp pmp/surface_mesh.h
    pmp/algorithms/barycentric_coordinates.h
    pmp/algorithms/curvature.cpp pmp/algorithms/curvature.h
    pmp/algorithms/decimation.cpp pmp/algorithms/decimation.h
    pmp/algorithms/differential_geometry.cpp pmp/algorithms/differential_geometry.h
    pmp/algorithms/distance_point_triangle.cpp pmp/algorithms/distance_point_triangle.h
    pmp/algorithms/fairing.cpp pmp/algorithms/fairing.h
    pmp/algorithms/features.cpp pmp/algorithms/features.h
    pmp/algorithms/geodesics.cpp pmp/algorithms/geodesics.h
    pmp/algorithms/hole_filling.cpp pmp/algorithms/hole_filling.h
    pmp/algorithms/laplace.cpp pmp/algorithms/laplace.h
    pmp/algorithms/normals.cpp pmp/algorithms/normals.h
    pmp/algorithms/numerics.cpp pmp/algorithms/numerics.h
    pmp/algorithms/parameterization.cpp pmp/algorithms/parameterization.h
    pmp/algorithms/remeshing.cpp pmp/algorithms/remeshing.h
    pmp/algorithms/shapes.cpp pmp/algorithms/shapes.h
    pmp/algorithms/smoothing.cpp pmp/algorithms/smoothing.h
    pmp/algorithms/subdivision.cpp pmp/algorithms/subdivision.h
    pmp/algorithms/triangulation.cpp pmp/algorithms/triangulation.h
    pmp/algorithms/utilities.cpp pmp/algorithms/utilities.h
)

SET(IMGUI_SOURCE_FILES
    imgui/imgui-knobs.cpp imgui/imgui-knobs.h
    imgui/implot_items.cpp imgui/implot.cpp imgui/implot.h
    imgui/GraphEditor.cpp imgui/GraphEditor.h imgui/ImCurveEdit.cpp imgui/ImCurveEdit.h
    imgui/ImGradient.cpp imgui/ImGradient.h imgui/ImSequencer.cpp imgui/ImSequencer.h
    imgui/ImGuizmo.cpp imgui/ImGuizmo.h imgui/ImZoomSlider.h imgui/imspinner.h

	imgui/node-editor/imgui_bezier_math.h imgui/node-editor/imgui_extra_math.h
	imgui/node-editor/crude_json.cpp imgui/node-editor/crude_json.h
	imgui/node-editor/imgui_canvas.cpp imgui/node-editor/imgui_canvas.h
	imgui/node-editor/imgui_node_editor.cpp imgui/node-editor/imgui_node_editor.h
	imgui/node-editor/imgui_node_editor_api.cpp

    imgui/imgui.cpp imgui/imgui.h imgui/imconfig.h
    imgui/imgui_demo.cpp imgui/imgui_draw.cpp
    imgui/imgui_tables.cpp imgui/imgui_widgets.cpp
	imgui/imgui_impl_opengl3.cpp imgui/imgui_impl_opengl3.h
)
IF(VERSE_USE_EXTERNAL_GLES2 OR VERSE_USE_EXTERNAL_GLES3)
    # Do nothing
ELSE()
    SET(IMGUI_SOURCE_FILES ${IMGUI_SOURCE_FILES}
		imgui/imgui_impl_opengl2.cpp imgui/imgui_impl_opengl2.h)
ENDIF()
IF(MSVC AND MSVC_VERSION LESS 1909)
    # Disable md4c in VS2015
	ADD_DEFINITIONS(-DVERSE_NO_IMGUI_MD)
ELSE()
    SET(IMGUI_SOURCE_FILES ${IMGUI_SOURCE_FILES}
	    imgui/imgui_md.cpp imgui/imgui_md.h imgui/md4c.c imgui/md4c.h)
ENDIF()

SET(PINYIN_SOURCE_FILES
    pinyin/Cache.cpp pinyin/CandidateStubs.cpp
    pinyin/Ciku.cpp pinyin/CikuManager.cpp
    pinyin/Pinyin.cpp pinyin/PinyinBase.cpp
    pinyin/PinyinDivider.cpp pinyin/PinyinHanzi.cpp
    pinyin/Pinyin_Internal.cpp pinyin/Query.cpp
    pinyin/StringFunction.cpp pinyin/Pinyin.h
)

SET(TINYSPLINE_SOURCE_FILES
    tinyspline/parson.c tinyspline/parson.h
    tinyspline/tinyspline.c tinyspline/tinyspline.h
    tinyspline/tinysplinecxx.cxx tinyspline/tinysplinecxx.h
)

SET(METIS_SOURCE_FILES
    metis/metis.h metis/auxapi.c metis/balance.c metis/bucketsort.c metis/checkgraph.c
    metis/coarsen.c metis/compress.c metis/contig.c metis/debug.c metis/fm.c
    metis/fortran.c metis/frename.c metis/gklib.c metis/graph.c metis/initpart.c
    metis/kmetis.c metis/kwayfm.c metis/kwayrefine.c metis/mcutil.c metis/mesh.c
    metis/meshpart.c metis/minconn.c metis/mincover.c metis/mmd.c metis/ometis.c
    metis/options.c metis/parmetis.c metis/pmetis.c metis/refine.c metis/separator.c
    metis/sfm.c metis/srefine.c metis/stat.c metis/timing.c metis/util.c metis/wspace.c

    metis/gklib/b64.c metis/gklib/blas.c metis/gklib/cache.c metis/gklib/csr.c
    metis/gklib/error.c metis/gklib/evaluate.c metis/gklib/fkvkselect.c metis/gklib/fs.c
    metis/gklib/getopt.c metis/gklib/gkregex.c metis/gklib/gk_util.c metis/gklib/graph.c
    metis/gklib/htable.c metis/gklib/io.c metis/gklib/itemsets.c metis/gklib/mcore.c
    metis/gklib/memory.c metis/gklib/pqueue.c metis/gklib/random.c metis/gklib/rw.c
    metis/gklib/seq.c metis/gklib/sort.c metis/gklib/string.c metis/gklib/timers.c metis/gklib/tokenizer.c
)
IF(MSVC)
    SET(METIS_SOURCE_FILES ${METIS_SOURCE_FILES} metis/gklib/win32/adapt.c)
ENDIF(MSVC)

SET(MBEDTLS_SOURCE_FILES
    libhv/everest/everest.c libhv/everest/x25519.c libhv/everest/Hacl_Curve25519_joined.c
    libhv/mbedtls/aes.c libhv/mbedtls/aesni.c libhv/mbedtls/aria.c
    libhv/mbedtls/asn1parse.c libhv/mbedtls/asn1write.c libhv/mbedtls/base64.c
    libhv/mbedtls/bignum.c libhv/mbedtls/bignum_core.c libhv/mbedtls/bignum_mod.c
    libhv/mbedtls/bignum_mod_raw.c libhv/mbedtls/camellia.c libhv/mbedtls/ccm.c
    libhv/mbedtls/chacha20.c libhv/mbedtls/chachapoly.c libhv/mbedtls/cipher.c
    libhv/mbedtls/cipher_wrap.c libhv/mbedtls/constant_time.c libhv/mbedtls/cmac.c
    libhv/mbedtls/ctr_drbg.c libhv/mbedtls/des.c libhv/mbedtls/dhm.c libhv/mbedtls/ecdh.c
    libhv/mbedtls/ecdsa.c libhv/mbedtls/ecjpake.c libhv/mbedtls/ecp.c libhv/mbedtls/ecp_curves.c
    libhv/mbedtls/entropy.c libhv/mbedtls/entropy_poll.c libhv/mbedtls/error.c libhv/mbedtls/gcm.c
    libhv/mbedtls/hash_info.c libhv/mbedtls/hkdf.c libhv/mbedtls/hmac_drbg.c libhv/mbedtls/lmots.c
    libhv/mbedtls/lms.c libhv/mbedtls/md.c libhv/mbedtls/md5.c libhv/mbedtls/memory_buffer_alloc.c
    libhv/mbedtls/nist_kw.c libhv/mbedtls/oid.c libhv/mbedtls/padlock.c libhv/mbedtls/pem.c
    libhv/mbedtls/pk.c libhv/mbedtls/pk_wrap.c libhv/mbedtls/pkcs12.c libhv/mbedtls/pkcs5.c
    libhv/mbedtls/pkparse.c libhv/mbedtls/pkwrite.c libhv/mbedtls/platform.c libhv/mbedtls/platform_util.c
    libhv/mbedtls/poly1305.c libhv/mbedtls/psa_crypto.c libhv/mbedtls/psa_crypto_aead.c
    libhv/mbedtls/psa_crypto_cipher.c libhv/mbedtls/psa_crypto_client.c
    libhv/mbedtls/psa_crypto_driver_wrappers.c libhv/mbedtls/psa_crypto_ecp.c
    libhv/mbedtls/psa_crypto_hash.c libhv/mbedtls/psa_crypto_mac.c libhv/mbedtls/psa_crypto_pake.c
    libhv/mbedtls/psa_crypto_rsa.c libhv/mbedtls/psa_crypto_se.c libhv/mbedtls/psa_crypto_slot_management.c
    libhv/mbedtls/psa_crypto_storage.c libhv/mbedtls/psa_its_file.c libhv/mbedtls/ripemd160.c
    libhv/mbedtls/rsa.c libhv/mbedtls/rsa_alt_helpers.c libhv/mbedtls/sha1.c libhv/mbedtls/sha256.c
    libhv/mbedtls/sha512.c libhv/mbedtls/threading.c libhv/mbedtls/timing.c
    libhv/mbedtls/version.c libhv/mbedtls/version_features.c
    libhv/mbedtls/pkcs7.c libhv/mbedtls/x509.c libhv/mbedtls/x509_create.c libhv/mbedtls/x509_crl.c
    libhv/mbedtls/x509_crt.c libhv/mbedtls/x509_csr.c libhv/mbedtls/x509write_crt.c
    libhv/mbedtls/x509write_csr.c
    libhv/mbedtls/debug.c libhv/mbedtls/mps_reader.c libhv/mbedtls/mps_trace.c libhv/mbedtls/net_sockets.c
    libhv/mbedtls/ssl_cache.c libhv/mbedtls/ssl_ciphersuites.c libhv/mbedtls/ssl_client.c
    libhv/mbedtls/ssl_cookie.c libhv/mbedtls/ssl_debug_helpers_generated.c libhv/mbedtls/ssl_msg.c
    libhv/mbedtls/ssl_ticket.c libhv/mbedtls/ssl_tls.c libhv/mbedtls/ssl_tls12_client.c
    libhv/mbedtls/ssl_tls12_server.c libhv/mbedtls/ssl_tls13_keys.c libhv/mbedtls/ssl_tls13_server.c
    libhv/mbedtls/ssl_tls13_client.c libhv/mbedtls/ssl_tls13_generic.c
)

SET(LIBHV_SOURCE_FILES
    libhv/all/hbase.c libhv/all/herr.c libhv/all/hlog.c libhv/all/hmain.c
    libhv/all/hsocket.c libhv/all/htime.c libhv/all/hversion.c libhv/all/rbtree.c
    libhv/all/epoll.c libhv/all/evport.c libhv/all/hevent.c libhv/all/hloop.c
    libhv/all/iocp.c libhv/all/kqueue.c libhv/all/nio.c libhv/all/nlog.c
    libhv/all/noevent.c libhv/all/overlapio.c libhv/all/poll.c libhv/all/rudp.c
    libhv/all/select.c libhv/all/unpack.c libhv/all/kcp/hkcp.c libhv/all/kcp/ikcp.c
    libhv/all/httpdef.c libhv/all/http_parser.c libhv/all/multipart_parser.c
    libhv/all/websocket_parser.c libhv/all/wsdef.c libhv/all/mqtt_client.c libhv/all/mqtt_protocol.c
    libhv/all/dns.c libhv/all/ftp.c libhv/all/icmp.c libhv/all/smtp.c
    libhv/all/appletls.c libhv/all/gnutls.c libhv/all/hssl.c libhv/all/mbedtls.c
    libhv/all/nossl.c libhv/all/openssl.c libhv/all/wintls.c libhv/all/base64.c
    libhv/all/md5.c libhv/all/sha1.c
    libhv/all/hasync.cpp libhv/all/hdir.cpp libhv/all/hpath.cpp libhv/all/hstring.cpp
    libhv/all/hurl.cpp libhv/all/ifconfig.cpp libhv/all/iniparser.cpp libhv/all/RAII.cpp
    libhv/all/ThreadLocalStorage.cpp
    #libhv/all/EventLoopThreadPool_test.cpp libhv/all/EventLoopThread_test.cpp
    #libhv/all/EventLoop_test.cpp libhv/all/TcpClientEventLoop_test.cpp
    #libhv/all/TcpClient_test.cpp libhv/all/TcpServer_test.cpp
    #libhv/all/TimerThread_test.cpp libhv/all/UdpClient_test.cpp libhv/all/UdpServer_test.cpp
    libhv/all/Http1Parser.cpp libhv/all/Http2Parser.cpp libhv/all/HttpMessage.cpp
    libhv/all/HttpParser.cpp libhv/all/http_content.cpp
    libhv/all/WebSocketChannel.cpp libhv/all/WebSocketParser.cpp
    libhv/all/client/AsyncHttpClient.cpp libhv/all/client/WebSocketClient.cpp
    libhv/all/server/FileCache.cpp libhv/all/server/HttpHandler.cpp
    libhv/all/server/HttpServer.cpp libhv/all/server/HttpService.cpp
    libhv/all/client/http_client.cpp libhv/all/server/http_page.cpp libhv/hv.h
)

SET(KTX_SOURCE_FILES
    ktx/basisu/transcoder/basisu_containers.h ktx/basisu/transcoder/basisu_containers_impl.h
    ktx/basisu/transcoder/basisu_file_headers.h ktx/basisu/transcoder/basisu_transcoder_internal.h
    ktx/basisu/transcoder/basisu_transcoder_uastc.h ktx/basisu/transcoder/basisu_transcoder.cpp
    ktx/basisu/transcoder/basisu_transcoder.h ktx/basisu/transcoder/basisu.h ktx/basisu/zstd/zstd.c
    ktx/dfdutils/createdfd.c ktx/dfdutils/colourspaces.c ktx/dfdutils/dfd.h ktx/dfdutils/interpretdfd.c
    ktx/dfdutils/printdfd.c ktx/dfdutils/queries.c ktx/dfdutils/vk2dfd.c ktx/dfdutils/vk2dfd.inl
    ktx/dfdutils/vulkan/vk_platform.h ktx/dfdutils/vulkan/vulkan_core.h
    ktx/ktx.h ktx/basis_sgd.h ktx/basis_transcode.cpp ktx/checkheader.c ktx/etcdec.cxx ktx/etcunpack.cxx
    ktx/filestream.c ktx/filestream.h ktx/formatsize.h ktx/gl_format.h ktx/hashlist.c ktx/info.c
    ktx/ktxint.h ktx/memstream.c ktx/memstream.h ktx/strings.c ktx/swap.c ktx/texture.c ktx/texture.h
    ktx/texture2.c ktx/texture2.h ktx/uthash.h ktx/vk_format.h ktx/vkformat_check.c
    ktx/vkformat_enum.h ktx/vkformat_str.c ktx/gl_funcs.c ktx/gl_funcs.h ktx/glloader.c
    ktx/texture1.c ktx/texture1.h ktx/basisu/encoder/basisu_backend.cpp ktx/basisu/encoder/basisu_backend.h
    ktx/basis_encode.cpp ktx/astc_encode.cpp ktx/writer1.c ktx/writer2.c
    ktx/basisu/encoder/basisu_basis_file.cpp ktx/basisu/encoder/basisu_basis_file.h
    ktx/basisu/encoder/basisu_bc7enc.cpp ktx/basisu/encoder/basisu_bc7enc.h
    ktx/basisu/encoder/basisu_comp.cpp ktx/basisu/encoder/basisu_comp.h
    ktx/basisu/encoder/basisu_enc.cpp ktx/basisu/encoder/basisu_enc.h
    ktx/basisu/encoder/basisu_etc.cpp ktx/basisu/encoder/basisu_etc.h
    ktx/basisu/encoder/basisu_frontend.cpp ktx/basisu/encoder/basisu_frontend.h
    ktx/basisu/encoder/basisu_gpu_texture.cpp ktx/basisu/encoder/basisu_gpu_texture.h
    ktx/basisu/encoder/basisu_kernels_declares.h ktx/basisu/encoder/basisu_kernels_imp.h
    ktx/basisu/encoder/basisu_kernels_sse.cpp ktx/basisu/encoder/basisu_miniz.h
    ktx/basisu/encoder/basisu_opencl.cpp ktx/basisu/encoder/basisu_opencl.h
    ktx/basisu/encoder/basisu_pvrtc1_4.cpp ktx/basisu/encoder/basisu_pvrtc1_4.h
    ktx/basisu/encoder/basisu_resample_filters.cpp ktx/basisu/encoder/basisu_resampler_filters.h
    ktx/basisu/encoder/basisu_resampler.cpp ktx/basisu/encoder/basisu_resampler.h
    ktx/basisu/encoder/basisu_ssim.cpp ktx/basisu/encoder/basisu_ssim.h
    ktx/basisu/encoder/basisu_uastc_enc.cpp ktx/basisu/encoder/basisu_uastc_enc.h
    ktx/basisu/encoder/cppspmd_flow.h ktx/basisu/encoder/cppspmd_math.h
    ktx/basisu/encoder/cppspmd_math_declares.h ktx/basisu/encoder/cppspmd_sse.h
    ktx/basisu/encoder/cppspmd_type_aliases.h
)

SET(MARL_SOURCE_FILES
    marl/debug.cpp marl/memory.cpp marl/scheduler.cpp marl/thread.cpp marl/trace.cpp)
IF(NOT MSVC)
    SET(MARL_SOURCE_FILES ${MARL_SOURCE_FILES}
        marl/osfiber_aarch64.c marl/osfiber_arm.c
        marl/osfiber_asm_aarch64.S marl/osfiber_asm_arm.S
        marl/osfiber_asm_loongarch64.S marl/osfiber_asm_mips64.S
        marl/osfiber_asm_ppc64.S marl/osfiber_asm_rv64.S
        marl/osfiber_asm_x64.S marl/osfiber_asm_x86.S
        marl/osfiber_loongarch64.c marl/osfiber_mips64.c
        marl/osfiber_ppc64.c marl/osfiber_rv64.c
        marl/osfiber_x64.c marl/osfiber_x86.c
        marl/osfiber_emscripten.cpp
    )
    SET_SOURCE_FILES_PROPERTIES(
        marl/osfiber_asm_aarch64.S marl/osfiber_asm_arm.S
        marl/osfiber_asm_loongarch64.S marl/osfiber_asm_mips64.S
        marl/osfiber_asm_ppc64.S marl/osfiber_asm_x64.S marl/osfiber_asm_x86.S
        PROPERTIES LANGUAGE C
    )
ENDIF(NOT MSVC)

SET(RECAST_SOURCE_FILES
    recastnavigation/Detour/DetourAlloc.cpp recastnavigation/Detour/DetourAssert.cpp
    recastnavigation/Detour/DetourNode.cpp recastnavigation/Detour/DetourNavMesh.cpp
    recastnavigation/Detour/DetourNavMeshBuilder.cpp recastnavigation/Detour/DetourNavMeshQuery.cpp
    recastnavigation/Detour/DetourCommon.cpp recastnavigation/Detour/DetourCommon.h
    recastnavigation/DetourCrowd/DetourLocalBoundary.cpp recastnavigation/DetourCrowd/DetourObstacleAvoidance.cpp
    recastnavigation/DetourCrowd/DetourPathCorridor.cpp recastnavigation/DetourCrowd/DetourPathQueue.cpp
    recastnavigation/DetourCrowd/DetourProximityGrid.cpp
    recastnavigation/DetourCrowd/DetourCrowd.cpp recastnavigation/DetourCrowd/DetourCrowd.h
    recastnavigation/DetourTileCache/DetourTileCache.cpp recastnavigation/DetourTileCache/DetourTileCache.h
    recastnavigation/DetourTileCache/DetourTileCacheBuilder.cpp
    recastnavigation/Recast/RecastAlloc.cpp recastnavigation/Recast/RecastArea.cpp
    recastnavigation/Recast/RecastAssert.cpp recastnavigation/Recast/RecastContour.cpp
    recastnavigation/Recast/RecastFilter.cpp recastnavigation/Recast/RecastLayers.cpp
    recastnavigation/Recast/RecastMesh.cpp recastnavigation/Recast/RecastMeshDetail.cpp
    recastnavigation/Recast/RecastRasterization.cpp recastnavigation/Recast/RecastRegion.cpp
    recastnavigation/Recast/Recast.cpp recastnavigation/Recast/Recast.h
)

SET(THORVG_VERSION "1.2.0")
FILE(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/3rdparty/thorvg")
SET(THORVG_CPU_ENGINE_SUPPORT ON)
SET(THORVG_PARTIAL_RENDER_SUPPORT ON)
SET(THORVG_FILE_IO_SUPPORT ON)
SET(THORVG_SFNT_LOADER_SUPPORT ON)
SET(THORVG_TTF_LOADER_SUPPORT ON)
SET(THORVG_OTF_LOADER_SUPPORT ON)
SET(THORVG_SVG_LOADER_SUPPORT ON)
IF(NOT USE_WASM_OPTIONS)
    SET(THORVG_THREAD_SUPPORT ON)
ENDIF()
IF(OPENMP_FOUND)
    SET(THORVG_OPENMP_SUPPORT ON)
ENDIF()
IF(WIN32)
    SET(WIN32_LEAN_AND_MEAN ON)
ENDIF()
CONFIGURE_FILE(thorvg/thorvg_config.h.in "${CMAKE_BINARY_DIR}/3rdparty/thorvg/thorvg_config.h")

SET(THORVG_SOURCE_FILES
    thorvg/inc/thorvg.h
    thorvg/src/common/tvgAllocator.h thorvg/src/common/tvgArray.cpp thorvg/src/common/tvgArray.h
    thorvg/src/common/tvgColor.h thorvg/src/common/tvgCommon.h thorvg/src/common/tvgCompressor.cpp
    thorvg/src/common/tvgCompressor.h thorvg/src/common/tvgInlist.h thorvg/src/common/tvgLock.h
    thorvg/src/common/tvgMap.h thorvg/src/common/tvgMath.cpp thorvg/src/common/tvgMath.h
    thorvg/src/common/tvgStr.cpp thorvg/src/common/tvgStr.h

    thorvg/src/renderer/tvgAccessor.cpp thorvg/src/renderer/tvgAccessor.h
    thorvg/src/renderer/tvgAnimation.cpp thorvg/src/renderer/tvgAnimation.h
    thorvg/src/renderer/tvgCanvas.cpp thorvg/src/renderer/tvgCanvas.h
    thorvg/src/renderer/tvgFill.cpp thorvg/src/renderer/tvgFill.h
    thorvg/src/renderer/tvgInitializer.cpp thorvg/src/renderer/tvgLoader.h
    thorvg/src/renderer/tvgLoaderMgr.cpp thorvg/src/renderer/tvgLoaderMgr.h
    thorvg/src/renderer/tvgPaint.cpp thorvg/src/renderer/tvgPaint.h
    thorvg/src/renderer/tvgPicture.cpp thorvg/src/renderer/tvgPicture.h
    thorvg/src/renderer/tvgRender.cpp thorvg/src/renderer/tvgRender.h
    thorvg/src/renderer/tvgSaveModule.h thorvg/src/renderer/tvgSaver.cpp
    thorvg/src/renderer/tvgScene.cpp thorvg/src/renderer/tvgScene.h
    thorvg/src/renderer/tvgShape.cpp thorvg/src/renderer/tvgShape.h
    thorvg/src/renderer/tvgTaskScheduler.cpp thorvg/src/renderer/tvgTaskScheduler.h
    thorvg/src/renderer/tvgText.cpp thorvg/src/renderer/tvgText.h

    thorvg/src/renderer/cpu_engine/tvgSwBlendOp.cpp thorvg/src/renderer/cpu_engine/tvgSwCommon.h
    thorvg/src/renderer/cpu_engine/tvgSwFill.cpp thorvg/src/renderer/cpu_engine/tvgSwImage.cpp
    thorvg/src/renderer/cpu_engine/tvgSwMemPool.cpp thorvg/src/renderer/cpu_engine/tvgSwPostEffect.cpp
    thorvg/src/renderer/cpu_engine/tvgSwRaster.cpp thorvg/src/renderer/cpu_engine/tvgSwRasterCore.cpp
    thorvg/src/renderer/cpu_engine/tvgSwRasterCore.h thorvg/src/renderer/cpu_engine/tvgSwRasterTexmap.h
    thorvg/src/renderer/cpu_engine/tvgSwRenderer.cpp thorvg/src/renderer/cpu_engine/tvgSwRenderer.h
    thorvg/src/renderer/cpu_engine/tvgSwRle.cpp thorvg/src/renderer/cpu_engine/tvgSwShape.cpp
    thorvg/src/renderer/cpu_engine/tvgSwStroke.cpp thorvg/src/renderer/cpu_engine/tvgSwUtil.cpp

    thorvg/src/modules/raw/tvgRawLoader.cpp thorvg/src/modules/raw/tvgRawLoader.h
    thorvg/src/modules/sfnt/tvgOtfReader.cpp thorvg/src/modules/sfnt/tvgOtfReader.h
    thorvg/src/modules/sfnt/tvgSfntLoader.cpp thorvg/src/modules/sfnt/tvgSfntLoader.h
    thorvg/src/modules/sfnt/tvgSfntReader.cpp thorvg/src/modules/sfnt/tvgSfntReader.h
    thorvg/src/modules/sfnt/tvgTtfReader.cpp thorvg/src/modules/sfnt/tvgTtfReader.h
    thorvg/src/modules/svg/tvgSvgBuilder.cpp thorvg/src/modules/svg/tvgSvgBuilder.h
    thorvg/src/modules/svg/tvgSvgCommon.h thorvg/src/modules/svg/tvgSvgCssStyle.cpp
    thorvg/src/modules/svg/tvgSvgCssStyle.h thorvg/src/modules/svg/tvgSvgLoader.cpp
    thorvg/src/modules/svg/tvgSvgLoader.h thorvg/src/modules/svg/tvgSvgPath.cpp
    thorvg/src/modules/svg/tvgSvgPath.h thorvg/src/modules/svg/tvgSvgUtil.cpp
    thorvg/src/modules/svg/tvgSvgUtil.h thorvg/src/modules/svg/tvgXmlParser.cpp
    thorvg/src/modules/svg/tvgXmlParser.h
)

# CPU raster SIMD dispatch, mirroring ThorVG's meson option. The actual -mavx2 flags are
# already added globally by the root CMakeLists once the CPU supports AVX2.
IF("avx2" IN_LIST VERSE_SIMD_FEATURES)
    ADD_DEFINITIONS(-DTHORVG_AVX_SUPPORT)
    SET(THORVG_SOURCE_FILES ${THORVG_SOURCE_FILES}
        thorvg/src/renderer/cpu_engine/tvgSwRasterSimd.cpp)
ELSEIF(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|ARM64|armv8")
    ADD_DEFINITIONS(-DTHORVG_NEON_SUPPORT)
    SET(THORVG_SOURCE_FILES ${THORVG_SOURCE_FILES}
        thorvg/src/renderer/cpu_engine/tvgSwRasterSimd.cpp)
ENDIF()

SET(RLOTTIE_SOURCE_FILES
    rlottie/rlottie.h rlottie/rlottie_capi.h rlottie/rlottiecommon.h
    rlottie/vector/vrect.cpp rlottie/vector/vdasher.cpp rlottie/vector/vbrush.cpp rlottie/vector/vbitmap.cpp
    rlottie/vector/vpainter.cpp rlottie/vector/vdrawhelper_common.cpp rlottie/vector/vdrawhelper.cpp
    rlottie/vector/vdrawhelper_sse2.cpp rlottie/vector/vdrawhelper_neon.cpp rlottie/vector/vrle.cpp
    rlottie/vector/vpath.cpp rlottie/vector/vpathmesure.cpp rlottie/vector/vmatrix.cpp rlottie/vector/velapsedtimer.cpp
    rlottie/vector/vdebug.cpp rlottie/vector/vinterpolator.cpp rlottie/vector/vbezier.cpp rlottie/vector/vraster.cpp
    rlottie/vector/vdrawable.cpp rlottie/vector/vimageloader.cpp rlottie/vector/varenaalloc.cpp
    rlottie/vector/v_ft_math.cpp rlottie/vector/v_ft_raster.cpp rlottie/vector/v_ft_stroker.cpp
    rlottie/lottie/lottieitem.cpp rlottie/lottie/lottieitem_capi.cpp rlottie/lottie/lottieloader.cpp
    rlottie/lottie/lottiemodel.cpp rlottie/lottie/lottieproxymodel.cpp rlottie/lottie/lottieparser.cpp
    rlottie/lottie/lottieanimation.cpp rlottie/lottie/lottiekeypath.cpp rlottie/lottie/zip/zip.cpp
    rlottie/lottieanimation_capi.cpp rlottie/stb_lottie_image.cpp
)

SET(TWEENY_SOURCE_FILES
    tweeny/tween.h tweeny/tween.tcc tweeny/tweeny.h tweeny/tweeny.tcc
    tweeny/tweenone.tcc tweeny/tweenpoint.tcc
)

SET(FILTER_SOURCE_FILES
    filters/Fir1.cpp filters/Fir1.h filters/Common.h filters/Biquad.cpp filters/Biquad.h
    filters/Butterworth.cpp filters/Butterworth.h filters/Cascade.cpp filters/Cascade.h
    filters/PoleFilter.cpp filters/PoleFilter.h
)

SET(RASTERIZER_SOURCE_FILES
    rasterizer/Rasterizer.cpp rasterizer/Rasterizer.h
    rasterizer/QuadDecomposition.cpp rasterizer/QuadDecomposition.h
    rasterizer/SurfaceAreaHeuristic.cpp rasterizer/SurfaceAreaHeuristic.h
    rasterizer/Occluder.cpp rasterizer/Occluder.h rasterizer/VectorMath.h
)

SET(SPZ_SOURCE_FILES
    spz/load-spz.cc spz/load-spz.h spz/splat-c-types.cc spz/splat-c-types.h
    spz/splat-types.cc spz/splat-types.h
    GaussForge/model_info.cpp GaussForge/validate.cpp GaussForge/registry.cpp
    GaussForge/ply_reader.cpp GaussForge/ply_writer.cpp GaussForge/ply_auto.cpp
    GaussForge/ply_compressed_reader.cpp GaussForge/ply_compressed_writer.cpp
    GaussForge/ksplat_reader.cpp GaussForge/splat_reader.cpp GaussForge/spz_reader.cpp
    GaussForge/ksplat_writer.cpp GaussForge/splat_writer.cpp GaussForge/spz_writer.cpp
    GaussForge/gf/io/reader.h GaussForge/gf/io/writer.h GaussForge/gf/io/registry.h
    GaussForge/gf/core/model_info.h GaussForge/gf/core/validate.h
)

SET(DISCREGRID_SOURCE_FILES
    Discregrid/mesh/entity_containers.cpp Discregrid/mesh/entity_iterators.cpp
    Discregrid/mesh/triangle_mesh.cpp Discregrid/utility/timing.cpp
    Discregrid/discrete_grid.cpp Discregrid/discrete_grid.hpp
    Discregrid/cubic_lagrange_discrete_grid.cpp Discregrid/cubic_lagrange_discrete_grid.hpp
    Discregrid/gauss_quadrature.cpp Discregrid/gauss_quadrature.hpp
)

SET(MESHOPTIMIZER_SOURCE_FILES
    meshoptimizer/meshoptimizer.h meshoptimizer/allocator.cpp meshoptimizer/clusterizer.cpp
    meshoptimizer/indexanalyzer.cpp meshoptimizer/indexcodec.cpp meshoptimizer/indexgenerator.cpp
    meshoptimizer/meshletcodec.cpp meshoptimizer/meshletutils.cpp meshoptimizer/opacitymap.cpp
    meshoptimizer/overdrawoptimizer.cpp meshoptimizer/partition.cpp meshoptimizer/quantization.cpp
    meshoptimizer/rasterizer.cpp meshoptimizer/remesher.cpp meshoptimizer/simplifier.cpp
    meshoptimizer/spatialorder.cpp meshoptimizer/stripifier.cpp meshoptimizer/tangentspace.cpp
    meshoptimizer/vcacheoptimizer.cpp meshoptimizer/vertexcodec.cpp meshoptimizer/vertexfilter.cpp
    meshoptimizer/vfetchoptimizer.cpp
)

SET(SHAPELIB_SOURCE_FILES
    shapelib/shpopen.c shapelib/dbfopen.c shapelib/safileio.c
    shapelib/shptree.c shapelib/sbnsearch.c shapelib/shapefil.h
    shapelib/shapefil_private.h shapelib/shapelib.def
)

SET(HDBSCAN_SOURCE_FILES
    hdbscan/Distance/IDistanceCalculator.cpp hdbscan/Distance/EuclideanDistance.cpp
    hdbscan/Distance/ManhattanDistance.cpp hdbscan/Utils/bitSet.cpp hdbscan/Hdbscan/hdbscan.cpp
    hdbscan/HdbscanStar/hdbscanAlgorithm.cpp hdbscan/HdbscanStar/hdbscanConstraint.cpp
    hdbscan/HdbscanStar/cluster.cpp hdbscan/HdbscanStar/outlierScore.cpp hdbscan/HdbscanStar/undirectedGraph.cpp
    hdbscan/Runner/hdbscanParameters.cpp hdbscan/Runner/hdbscanResult.cpp hdbscan/Runner/hdbscanRunner.cpp
    hdbscan/Hdbscan/hdbscan.hpp hdbscan/HdbscanStar/hdbscanAlgorithm.hpp
)

SET(SMPLXPP_SOURCE_FILES
    smplxpp/body.cpp smplxpp/model.cpp smplxpp/sequence.cpp smplxpp/util.cpp
    smplxpp/cnpy.cpp smplxpp/smplx/defs.hpp smplxpp/smplx/smplx.hpp
)

SET(BYTETRACK_SOURCE_FILES
    ByteTrack/BYTETracker.cpp ByteTrack/BYTETracker.h ByteTrack/STrack.cpp ByteTrack/STrack.h
    ByteTrack/KalmanFilter.cpp ByteTrack/KalmanFilter.h ByteTrack/Rect.cpp ByteTrack/Rect.h
    ByteTrack/Object.cpp ByteTrack/Object.h ByteTrack/lapjv.cpp ByteTrack/lapjv.h
)

SET(MLT_SOURCE_FILES
    mlt/decoder.cpp mlt/decode/geometry.hpp mlt/decode/int.cpp mlt/decode/int.hpp
    mlt/decode/property.hpp mlt/decode/string.hpp mlt/feature.cpp mlt/geometry_vector.cpp
    mlt/layer.cpp mlt/metadata/stream.cpp mlt/metadata/tileset.cpp mlt/properties.cpp
    mlt/util/morton_curve.hpp mlt/util/raw.hpp mlt/util/rle.cpp mlt/util/rle.hpp
    mlt/util/space_filling_curve.hpp mlt/util/vectorized.hpp mlt/util/zigzag.hpp
    mlt/common.hpp mlt/decoder.hpp mlt/feature.hpp mlt/geometry.hpp mlt/tile.hpp
    mlt/geometry_vector.hpp mlt/layer.hpp mlt/polyfill.hpp mlt/projection.hpp mlt/properties.hpp
)

SET(BOX3D_SOURCE_FILES
	box3d/aabb.c box3d/aabb.h box3d/algorithm.h box3d/arena_allocator.c box3d/arena_allocator.h
	box3d/base.h box3d/bitset.c box3d/bitset.h box3d/block_allocator.c box3d/block_allocator.h box3d/body.c
	box3d/body.h box3d/box3d.h box3d/box3d.natvis box3d/broad_phase.c box3d/broad_phase.h box3d/capsule.c
	box3d/collision.h box3d/compound.c box3d/compound.h box3d/config.h box3d/constants.h
	box3d/constraint_graph.c box3d/constraint_graph.h box3d/contact.c box3d/contact.h
	box3d/contact_solver.c box3d/contact_solver.h box3d/contact_solver_wide.inl box3d/container.h
	box3d/convex_manifold.c box3d/convex_manifold_wide.inl box3d/core.c box3d/core.h box3d/ctz.h
	box3d/distance.c box3d/distance_joint.c box3d/dynamic_tree.c box3d/dynamic_tree.h box3d/height_field.c
	box3d/hull.c box3d/hull.h box3d/id.h box3d/id_pool.c box3d/id_pool.h box3d/island.c box3d/island.h
	box3d/joint.c box3d/joint.h box3d/manifold.c box3d/manifold.h box3d/math_functions.c
	box3d/math_functions.h box3d/math_internal.h box3d/mesh.c box3d/mesh_contact.c
	box3d/motion_lock_joint.c box3d/motor_joint.c box3d/mover.c box3d/mover_joint.c box3d/name_cache.c
	box3d/name_cache.h box3d/parallel_for.c box3d/parallel_for.h box3d/parallel_joint.c
	box3d/physics_world.c box3d/physics_world.h box3d/platform.h box3d/pogo_joint.c box3d/prismatic_joint.c
	box3d/qsort.h box3d/rapidhash.h box3d/recording.c box3d/recording.h box3d/recording_ops.inl
	box3d/replay.c box3d/replay.h box3d/revolute_joint.c box3d/scheduler.c box3d/scheduler.h box3d/sensor.c
	box3d/sensor.h box3d/shape.c box3d/shape.h box3d/simd.c box3d/simd.h box3d/simd_avx2.h
	box3d/simd_neon.h box3d/simd_scalar.h box3d/simd_sse2.h box3d/simd_wide.h box3d/solver.c box3d/solver.h
	box3d/solver_set.c box3d/solver_set.h box3d/sphere.c box3d/spherical_joint.c box3d/table.c
	box3d/table.h box3d/timer.c box3d/tire_joint.c box3d/triangle_manifold.c box3d/types.c box3d/types.h
	box3d/verstable.h box3d/weld_joint.c box3d/wheel_joint.c box3d/wide4.c box3d/wide8.c
	box3d/world_snapshot.c box3d/world_snapshot.h
)

# Box3D 0.2.0: C17 sources; wide8.c uses AVX2 on MSVC x64 (runtime-dispatched, SSE2 fallback)
SET(BOX3D_C_FILES ${BOX3D_SOURCE_FILES})
LIST(FILTER BOX3D_C_FILES INCLUDE REGEX "\\.c$")
IF(MSVC)
	SET_SOURCE_FILES_PROPERTIES(${BOX3D_C_FILES} PROPERTIES COMPILE_FLAGS "/std:c17")
	IF(CMAKE_SIZEOF_VOID_P EQUAL 8 AND NOT CMAKE_C_COMPILER_ID STREQUAL "Clang")
		SET_SOURCE_FILES_PROPERTIES(box3d/wide8.c PROPERTIES COMPILE_FLAGS "/std:c17 /arch:AVX2")
	ENDIF()
ELSEIF(EMSCRIPTEN)
	# Box3D selects its SSE2 path for B3_CPU_WASM; Emscripten's compat SSE headers
	# require __SSE2__ (via -msse2) on top of the global -msimd128 flag.
	SET_SOURCE_FILES_PROPERTIES(${BOX3D_C_FILES} PROPERTIES COMPILE_FLAGS "-std=c17 -msse2")
ELSE()
	SET_SOURCE_FILES_PROPERTIES(${BOX3D_C_FILES} PROPERTIES COMPILE_FLAGS "-std=c17")
ENDIF()

SET(OPENCHISEL_SOURCE_FILES
    open_chisel/camera/Intrinsics.cpp open_chisel/camera/PinholeCamera.cpp open_chisel/geometry/AABB.cpp
    open_chisel/geometry/Frustum.cpp open_chisel/geometry/Plane.cpp open_chisel/geometry/Raycast.cpp
    open_chisel/io/PLY.cpp open_chisel/marching_cubes/MarchingCubes.cpp open_chisel/mesh/Mesh.cpp
    open_chisel/pointcloud/PointCloud.cpp open_chisel/Chunk.cpp open_chisel/ChunkManager.cpp
    open_chisel/ColorVoxel.cpp open_chisel/DistVoxel.cpp open_chisel/ProjectionIntegrator.cpp
    open_chisel/Chisel.cpp open_chisel/Chisel.h
)

# InteractiveMeshBool is a header-style library: its .cpp files must all be included in one
# translation unit (see InteractiveMeshBool.cpp). Do not add the individual .cpp files here.
SET(INTERACTIVEMESHBOOL_SOURCE_FILES
    InteractiveMeshBool/InteractiveMeshBool.cpp InteractiveMeshBool/InteractiveMeshBool.h
    InteractiveMeshBool/aux_structure.h InteractiveMeshBool/fast_trimesh.h
    InteractiveMeshBool/intersection_classification.h InteractiveMeshBool/processing.h
    InteractiveMeshBool/solve_intersections.h InteractiveMeshBool/triangle_soup.h
    InteractiveMeshBool/triangulation.h InteractiveMeshBool/booleans.h
    InteractiveMeshBool/foctree.h
)
# The exact geometric predicates in InteractiveMeshBool depend on non-contracted
# floating-point arithmetic. Building it with -mfma (part of VERSE_SIMD_FEATURES on x86)
# makes it crash on ordinary box/box booleans, so disable FP contraction for this file.
IF(MSVC)
    SET_SOURCE_FILES_PROPERTIES(InteractiveMeshBool/InteractiveMeshBool.cpp
                                PROPERTIES COMPILE_FLAGS "/fp:strict")
ELSE()
    SET_SOURCE_FILES_PROPERTIES(InteractiveMeshBool/InteractiveMeshBool.cpp
                                PROPERTIES COMPILE_FLAGS "-ffp-contract=off -fno-fast-math")
ENDIF()

SET(DEPTHANYTHING3_SOURCE_FILES
    depthanything3/model_loader.cpp depthanything3/backend.cpp depthanything3/image_io.cpp
    depthanything3/preprocess.cpp depthanything3/rope2d.cpp depthanything3/uv_posembed.cpp
    depthanything3/attention.cpp depthanything3/vit_block.cpp depthanything3/dino_backbone.cpp
    depthanything3/dpt_blocks.cpp depthanything3/winograd.cpp depthanything3/dpt_head.cpp
    depthanything3/gs_head.cpp depthanything3/gs_adapter.cpp depthanything3/reconstruct.cpp
    depthanything3/colmap_export.cpp depthanything3/cam_pose.cpp depthanything3/linalg.cpp
    depthanything3/sim3.cpp depthanything3/stream.cpp depthanything3/fuse.cpp
    depthanything3/tsdf.cpp depthanything3/icp.cpp depthanything3/posegraph.cpp
    depthanything3/ray_pose.cpp depthanything3/nested.cpp depthanything3/engine.cpp
    depthanything3/quantize.cpp depthanything3/da_capi.cpp depthanything3/da_capi.h
)

SET(FREESPLATTER_SOURCE_FILES
    freesplatter/backend.cpp freesplatter/gguf_loader.cpp
    freesplatter/model.cpp freesplatter/image.cpp freesplatter/pose.cpp
    freesplatter/free_splatter.cpp freesplatter/free_splatter.h
)

SET(SKINTOKENS_SOURCE_FILES
    skintokens/backend.cpp skintokens/binding.cpp skintokens/c_api.cpp
    skintokens/gguf.cpp skintokens/glb.cpp skintokens/mesh_encoder.cpp
    skintokens/model.cpp skintokens/qwen.cpp skintokens/retarget.cpp
    skintokens/skinning.cpp skintokens/skin_vae.cpp skintokens/tokenizer.cpp
    skintokens/weights.cpp skintokens/skintokens.h skintokens/skintokens.hpp
)

SET(TRELLIS2_SOURCE_FILES
    trellis2/trellis2.cpp trellis2/trellis2.h trellis2/trellis2_capi.cpp trellis2/trellis2_capi.h
    trellis2/mesh_export.cpp trellis2/mesh_export.h trellis2/print_remesh.cpp trellis2/print_remesh.h
)

# LZMA SDK decoder (public domain) used by decompressXz() for .xz containers
SET(LZMA_SOURCE_FILES
    lzma/LzmaDec.c lzma/LzmaDec.h lzma/Lzma2Dec.c lzma/Lzma2Dec.h lzma/7zTypes.h
)

SOURCE_GROUP("ApproxMVBB Files" FILES ${APPROXMVBB_SOURCE_FILES})
SOURCE_GROUP("ThorVG Files" FILES ${THORVG_SOURCE_FILES})
SOURCE_GROUP("ByteTrack Files" FILES ${BYTETRACK_SOURCE_FILES})
SOURCE_GROUP("Box3D Files" FILES ${BOX3D_SOURCE_FILES})
SOURCE_GROUP("Depth-Anything3 Files" FILES ${DEPTHANYTHING3_SOURCE_FILES})
SOURCE_GROUP("DiscreGrid Files" FILES ${DISCREGRID_SOURCE_FILES})
SOURCE_GROUP("FIR & IIR Files" FILES ${FILTER_SOURCE_FILES})
SOURCE_GROUP("FreeSplatter Files" FILES ${FREESPLATTER_SOURCE_FILES})
SOURCE_GROUP("HDBScan Files" FILES ${HDBSCAN_SOURCE_FILES})
SOURCE_GROUP("ImGUI Files" FILES ${IMGUI_SOURCE_FILES})
SOURCE_GROUP("InteractiveMeshBoolean Files" FILES ${INTERACTIVEMESHBOOL_SOURCE_FILES})
SOURCE_GROUP("KTX Files" FILES ${KTX_SOURCE_FILES})
SOURCE_GROUP("LasZIP Files" FILES ${LASZIP_SOURCE_FILES})
SOURCE_GROUP("LevelDB Files" FILES ${LEVELDB_SOURCE_FILES})
SOURCE_GROUP("LZMA Files" FILES ${LZMA_SOURCE_FILES})
SOURCE_GROUP("LibHV Files" FILES ${LIBHV_SOURCE_FILES})
SOURCE_GROUP("libMETIS Files" FILES ${METIS_SOURCE_FILES})
SOURCE_GROUP("Marl Files" FILES ${MARL_SOURCE_FILES})
SOURCE_GROUP("MbedTLS Files" FILES ${MBEDTLS_SOURCE_FILES})
SOURCE_GROUP("MeshOptimizer Files" FILES ${MESHOPTIMIZER_SOURCE_FILES})
SOURCE_GROUP("MapLibre Tile Files" FILES ${MLT_SOURCE_FILES})
SOURCE_GROUP("Niantic SPZ Files" FILES ${SPZ_SOURCE_FILES})
SOURCE_GROUP("NormalMap Files" FILES ${NORMALMAP_SOURCE_FILES})
SOURCE_GROUP("OpenChisel Files" FILES ${OPENCHISEL_SOURCE_FILES})
SOURCE_GROUP("OzzAnimation Files" FILES ${OZZ_SOURCE_FILES})
SOURCE_GROUP("PinYin-IME Files" FILES ${PINYIN_SOURCE_FILES})
SOURCE_GROUP("PMP Files" FILES ${PMP_MCUT_SOURCE_FILES})
SOURCE_GROUP("Rasterizer Files" FILES ${RASTERIZER_SOURCE_FILES})
SOURCE_GROUP("RecastNavigation Files" FILES ${RECAST_SOURCE_FILES})
SOURCE_GROUP("RLottie Files" FILES ${RLOTTIE_SOURCE_FILES})
SOURCE_GROUP("Shapelib Files" FILES ${SHAPELIB_SOURCE_FILES})
SOURCE_GROUP("SkinTokens Files" FILES ${SKINTOKENS_SOURCE_FILES})
SOURCE_GROUP("SMPLX++ Files" FILES ${SMPLXPP_SOURCE_FILES})
SOURCE_GROUP("TinySpline Files" FILES ${TINYSPLINE_SOURCE_FILES})
SOURCE_GROUP("Trellis2 Files" FILES ${TRELLIS2_SOURCE_FILES})
SOURCE_GROUP("Tweeny Files" FILES ${TWEENY_SOURCE_FILES})
#######################

SET(SPLITBVH_SOURCE_FILES
    split_bvh/bbox.cpp split_bvh/bbox.h split_bvh/bvh.cpp split_bvh/bvh.h
    split_bvh/bvh_translator.cpp split_bvh/bvh_translator.h
    split_bvh/split_bvh.cpp split_bvh/split_bvh.h
    split_bvh/Vec2.h split_bvh/Vec3.h split_bvh/Vec4.h split_bvh/Mat4.h split_bvh/MathUtils.h
)

# nanousd (Apache-2.0): portable USD Core Spec data layer (USDA/USDC/USDZ read+write).
# Requires C++17; embedded into osgVerseDependency in static mode (NANOUSD_STATIC).
SET(NANOUSD_SOURCE_FILES
    nanousd/src/types.cpp nanousd/src/unicode_identifier.cpp nanousd/src/path.cpp
    nanousd/src/path_pool.cpp nanousd/src/relative_path.cpp nanousd/src/uri.cpp
    nanousd/src/value.cpp nanousd/src/asset_resolver.cpp nanousd/src/resource.cpp
    nanousd/src/usda_parser.cpp nanousd/src/usdc_parser.cpp nanousd/src/usdc_writer.cpp
    nanousd/src/usda_writer.cpp nanousd/src/usd_parser.cpp nanousd/src/usdz_package.cpp
    nanousd/src/lz4_decode.cpp nanousd/src/compose.cpp nanousd/src/stage.cpp
    nanousd/src/schema.cpp nanousd/src/clips.cpp nanousd/src/diagnostic.cpp
    nanousd/src/spline.cpp nanousd/src/xform.cpp nanousd/src/nanousd_backend.cpp
    nanousd/src/nanousdapi.cpp
)

SET(LIB_NAME osgVerseDependency)
SET(LIBRARY_FILES
	tiny_obj_loader.h tiny_gltf.h picojson.h nanoflann.hpp exprtk.hpp mio.hpp any.hpp VHACD.h RTree.h
    backward.hpp ghc/filesystem.hpp rapidxml/rapidxml.hpp rapidjson/rapidjson.h parallel_radix_sort.h
    nanoid/nanoid.cpp nanoid/nanoid.h nanoid/crypto_random.cpp nanoid/crypto_random.h heatmap.c heatmap.h
    sqlite3.c sqlite3.h ufbx.c ufbx.h libdeflate.c libdeflate.h tinyexr.h dkm_parallel.hpp lsqcpp.hpp
    mikktspace.c mikktspace.h laplacian_deformation.cpp laplacian_deformation.hpp lightmapper.h miniaudio.h
	xatlas.cpp xatlas.h mapbox/variant.hpp mapbox/geometry.hpp mapbox/polylabel.hpp mapbox/geojson.cpp minimp4.h
    GL/glew.c GL/glew.h xxYUV/rgb2yuv.cpp xxYUV/yuv2rgb.cpp xxYUV/cpu.cpp timeout.c timeout.h pmtiles.hpp
    clipper2/clipper.engine.cpp clipper2/clipper.offset.cpp clipper2/clipper.rectclip.cpp pybind11/pybind11.h
    parallel_hashmap/phmap.h bc7_rdo/rgbcx.h bc7_rdo/rgbcx.cpp flatgeobuf/packedrtree.cpp VRM.h
    ${APPROXMVBB_SOURCE_FILES} ${BOX3D_SOURCE_FILES} ${DISCREGRID_SOURCE_FILES} ${FILTER_SOURCE_FILES} ${THORVG_SOURCE_FILES}
    ${HDBSCAN_SOURCE_FILES} ${IMGUI_SOURCE_FILES} ${KTX_SOURCE_FILES} ${LASZIP_SOURCE_FILES} ${LEVELDB_SOURCE_FILES}
    ${LIBHV_SOURCE_FILES} ${MBEDTLS_SOURCE_FILES} ${MESHOPTIMIZER_SOURCE_FILES} ${METIS_SOURCE_FILES} ${NORMALMAP_SOURCE_FILES}
    ${OPENCHISEL_SOURCE_FILES} ${OZZ_SOURCE_FILES} ${PINYIN_SOURCE_FILES} ${PMP_MCUT_SOURCE_FILES} ${RECAST_SOURCE_FILES}
    ${RLOTTIE_SOURCE_FILES} ${SHAPELIB_SOURCE_FILES} ${SMPLXPP_SOURCE_FILES} ${SPZ_SOURCE_FILES} ${TINYSPLINE_SOURCE_FILES}
    ${SPLITBVH_SOURCE_FILES} ${TWEENY_SOURCE_FILES} ${LZMA_SOURCE_FILES}
)

### Check for other dependencies
IF("${VERSE_SYSTEM_ARCHITECT}" MATCHES "ARM")
    SET(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -ftree-vectorize -ffast-math")
    SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -ftree-vectorize -ffast-math")
ENDIF()

IF(VERSE_SUPPORT_CPP17)
    SET(LIBRARY_FILES ${LIBRARY_FILES} ${BYTETRACK_SOURCE_FILES} ${MLT_SOURCE_FILES} ${NANOUSD_SOURCE_FILES})
ENDIF(VERSE_SUPPORT_CPP17)

IF(CINOLIB_FOUND)
    SET(LIBRARY_FILES ${LIBRARY_FILES} ${INTERACTIVEMESHBOOL_SOURCE_FILES})
    INCLUDE_DIRECTORIES(${CINOLIB_INCLUDE_DIR})
ENDIF(CINOLIB_FOUND)

IF(GGML_FOUND AND VERSE_SUPPORT_CPP17)
    IF("avx512" IN_LIST VERSE_SIMD_FEATURES)
        SET(DEPTHANYTHING3_SOURCE_FILES ${DEPTHANYTHING3_SOURCE_FILES} winograd.cpp)
    ENDIF()
    SET(LIBRARY_FILES ${LIBRARY_FILES} ${DEPTHANYTHING3_SOURCE_FILES} ${SKINTOKENS_SOURCE_FILES}
                      ${FREESPLATTER_SOURCE_FILES} ${TRELLIS2_SOURCE_FILES})
    INCLUDE_DIRECTORIES(${GGML_INCLUDE_DIR})
ENDIF()

IF(NOT VERSE_USE_OHOS)
    SET(LIBRARY_FILES ${LIBRARY_FILES} ${MARL_SOURCE_FILES})
ENDIF()

IF(USE_WASM_OPTIONS)
    SET(LIBRARY_FILES ${LIBRARY_FILES} rlottie/rlottiewasm.cpp)
ELSEIF(VERSE_USE_OHOS)
    # SceneEditor links FileDialog::* from ui/Utilities.cpp, which calls tinyfd_*.
    # tinyfiledialogs.c compiles on OHOS and safely falls back when no display is
    # available, so include it to provide those symbols.
    SET(LIBRARY_FILES ${LIBRARY_FILES} tinyfiledialogs.c tinyfiledialogs.h)
ELSEIF(ANDROID OR IOS)
    # Do nothing?
ELSE()
    SET(LIBRARY_FILES ${LIBRARY_FILES} tinyfiledialogs.c tinyfiledialogs.h microprofile.cpp)
ENDIF()

### Add definitions
ADD_DEFINITIONS(-DApproxMVBB_BUILD_LIBRARY                                # ApproxMVBB
                -DGLEW_STATIC -DGLEW_NO_GLU                               # GLEW
                -DIMGUI_IMPL_OPENGL_LOADER_GLEW                           # imgui
                -DLASZIPDLL_EXPORTS                                       # laszip
                -DTVG_STATIC                                              # ThorVG
                -DLEVELDB_COMPILE_LIBRARY -DLEVELDB_HAS_PORT_CONFIG_H=1   # LevelDB
                -DHV_STATICLIB -DWITH_MBEDTLS                             # libhv / mbedtls
                -DRLOTTIE_STATIC                                         # Rlottie
                -DKHRONOS_STATIC -DLIBKTX -DKTX_FEATURE_KTX1 -DKTX_FEATURE_WRITE=1 -DKTX_OMIT_VULKAN=1  # libKTX
                -DBASISD_SUPPORT_KTX2_ZSTD=0 -DBASISD_SUPPORT_KTX2=1 -DBASISU_SUPPORT_OPENCL=0          # libKTX: BasisU
                -DUSINGZ                                                  # clipper2
                -DIDXTYPEWIDTH=32 -DREALTYPEWIDTH=32                      # METIS
                -DBOX3D_DOUBLE_PRECISION                                  # Box3D
                -D_ENABLE_EXTENDED_ALIGNED_STORAGE                        # ByteTrack @VS2017
                -DHAVE_UNORDERED_MAP=1 -D_USE_MATH_DEFINES)
IF(MSVC_VERSION LESS 1910)
    ADD_DEFINITIONS(-DWITHOUT_HTTP_CONTENT)  # libhv: disable use of json.hpp in VS2015
ENDIF()

IF(CMAKE_SIZEOF_VOID_P EQUAL 4)
    ADD_DEFINITIONS(-DEIGEN_DONT_ALIGN_STATICALLY)
ENDIF()

IF(OPENMP_FOUND)
    ADD_DEFINITIONS(-D__OPENMP__ -DWITH_OMP -DENABLE_OPENMP -DApproxMVBB_OPENMP_SUPPORT)
ENDIF(OPENMP_FOUND)

IF("sse4.2" IN_LIST VERSE_SIMD_FEATURES)
    ADD_DEFINITIONS(-DOZZ_SIMD_SSE4_2)
ELSEIF("sse4.1" IN_LIST VERSE_SIMD_FEATURES)
    ADD_DEFINITIONS(-DOZZ_SIMD_SSE4_1)
ELSEIF("ssse3" IN_LIST VERSE_SIMD_FEATURES)
    ADD_DEFINITIONS(-DOZZ_SIMD_SSSE3)
ELSEIF("sse3" IN_LIST VERSE_SIMD_FEATURES)
    ADD_DEFINITIONS(-DOZZ_SIMD_SSE3)
ELSEIF("avx2" IN_LIST VERSE_SIMD_FEATURES)
    ADD_DEFINITIONS(-DOZZ_SIMD_AVX2)
ELSEIF("avx" IN_LIST VERSE_SIMD_FEATURES)
    ADD_DEFINITIONS(-DOZZ_SIMD_AVX)
ELSEIF("sse2" IN_LIST VERSE_SIMD_FEATURES)
    ADD_DEFINITIONS(-DOZZ_SIMD_SSEx)
ENDIF()

IF(NOT USE_WASM_OPTIONS)
    # SIMD-based libktx does not compile with Emscripten at present
    IF("avx2" IN_LIST VERSE_SIMD_FEATURES)
        ADD_DEFINITIONS(-DBASISU_SUPPORT_SSE=1)
        IF(CMAKE_SIZEOF_VOID_P EQUAL 8)  # only for X64
            SET(LIBRARY_FILES ${LIBRARY_FILES} ${RASTERIZER_SOURCE_FILES})
        ENDIF()
    ELSEIF("avx" IN_LIST VERSE_SIMD_FEATURES)
        ADD_DEFINITIONS(-DBASISU_SUPPORT_SSE=1)
    ELSEIF("sse4.2" IN_LIST VERSE_SIMD_FEATURES)
        ADD_DEFINITIONS(-DBASISU_SUPPORT_SSE=1)
    ELSEIF("sse4.1" IN_LIST VERSE_SIMD_FEATURES)
        ADD_DEFINITIONS(-DBASISU_SUPPORT_SSE=1)
    ELSEIF("ssse3" IN_LIST VERSE_SIMD_FEATURES)
        ADD_DEFINITIONS(-DBASISU_SUPPORT_SSE=1)
    ELSEIF("sse3" IN_LIST VERSE_SIMD_FEATURES)
        # Do nothing
    ELSEIF("sse2" IN_LIST VERSE_SIMD_FEATURES)
        # Do nothing
    ELSEIF(CMAKE_ANDROID_ARCH_ABI STREQUAL "x86_64")
        ADD_DEFINITIONS(-DBOX3D_DISABLE_SIMD)
    ELSEIF(CMAKE_ANDROID_ARCH_ABI STREQUAL "x86")
        ADD_DEFINITIONS(-DBOX3D_DISABLE_SIMD)
    ELSE()
        ADD_DEFINITIONS(-DBOX3D_DISABLE_SIMD)
    ENDIF()
ENDIF(NOT USE_WASM_OPTIONS)

IF(WIN32)
    ADD_DEFINITIONS(-DUSE_GKREGEX                    # METIS
                    -DLEVELDB_PLATFORM_WINDOWS)
ELSE()
    ADD_DEFINITIONS(-DLEVELDB_PLATFORM_POSIX)
ENDIF()

IF(VERSE_USE_EXTERNAL_GLES2)
    IF(IOS)
        # iOS has no EGL (it renders through EAGL); GLEW_EGL would pull in
        # <EGL/eglplatform.h>, which the iPhoneOS SDK does not provide
        ADD_DEFINITIONS(-DIMGUI_IMPL_OPENGL_ES2)
    ELSE()
        ADD_DEFINITIONS(-DGLEW_EGL -DIMGUI_IMPL_OPENGL_ES2)
    ENDIF()
ELSEIF(VERSE_USE_EXTERNAL_GLES3)
    IF(IOS)
        ADD_DEFINITIONS(-DIMGUI_IMPL_OPENGL_ES3)
    ELSE()
        ADD_DEFINITIONS(-DGLEW_EGL -DIMGUI_IMPL_OPENGL_ES3)
        IF(APPLE)
            ADD_DEFINITIONS(-DGLEW_APPLE_GLX)
        ENDIF(APPLE)
    ENDIF()
ENDIF()

INCLUDE_DIRECTORIES(libhv libhv/all libhv/mbedtls imgui flatgeobuf stb ozz leveldb ktx ktx/basisu/zstd ktx/dfdutils
                    metis/gklib recastnavigation/Detour rlottie rlottie/vector nanobind smplxpp spz split_bvh
                    thorvg/inc thorvg/src/common thorvg/src/renderer thorvg/src/renderer/cpu_engine
                    thorvg/src/modules/raw thorvg/src/modules/sfnt thorvg/src/modules/svg
                    Discregrid GaussForge nanousd/include nanousd/src "${CMAKE_BINARY_DIR}/3rdparty/leveldb"
                    "${CMAKE_BINARY_DIR}/3rdparty/thorvg" ${THIRDPARTY_INCLUDE_DIRS})
NEW_LIBRARY(${LIB_NAME} STATIC)
TARGET_LINK_LIBRARIES(${LIB_NAME} ${THIRDPARTY_LIBRARIES})
TARGET_COMPILE_OPTIONS(${LIB_NAME} PUBLIC -D_SCL_SECURE_NO_WARNINGS)
IF(VERSE_SUPPORT_CPP17)
    # Static embed of nanousd: no DLL import/export, direct backend vtable lookup.
    TARGET_COMPILE_DEFINITIONS(${LIB_NAME} PUBLIC NANOUSD_STATIC)
    TARGET_COMPILE_DEFINITIONS(${LIB_NAME} PRIVATE NANOUSD_EMBEDDED_BACKEND)
    IF(WIN32)
        TARGET_LINK_LIBRARIES(${LIB_NAME} psapi)
    ENDIF()
ENDIF(VERSE_SUPPORT_CPP17)
IF(UNIX)
    TARGET_LINK_LIBRARIES(${LIB_NAME} dl)
ENDIF(UNIX)

SET(THIRDPARTY_INCLUDE_FILES any.hpp picojson.h backward.hpp)
SET(IMGUI_INCLUDE_FILES imgui/imgui.h imgui/imconfig.h imgui/ImGuizmo.h)
INSTALL(FILES ${THIRDPARTY_INCLUDE_FILES} DESTINATION ${INSTALL_INCDIR}/osgVerse COMPONENT libosgverse-dev)
INSTALL(FILES ${IMGUI_INCLUDE_FILES} DESTINATION ${INSTALL_INCDIR}/osgVerse/imgui COMPONENT libosgverse-dev)

# Vendored EnTT 3.16.0: header-only ECS, requires C++17. Its headers are part of
# osgVerseDependency's include tree (see the guarded include in the root CMakeLists).
# In C++14 builds the Script bridge and the sample game are left out as well.
IF(VERSE_SUPPORT_CPP17)
    INSTALL(DIRECTORY entt/include/entt/ DESTINATION ${INSTALL_INCDIR}/osgVerse/entt COMPONENT libosgverse-dev)
    INSTALL(FILES entt/LICENSE DESTINATION ${INSTALL_INCDIR}/osgVerse/entt COMPONENT libosgverse-dev)
ENDIF(VERSE_SUPPORT_CPP17)

