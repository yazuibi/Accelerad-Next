cmake_minimum_required(VERSION 3.22)
project(AcceleradNext VERSION 0.4.1 LANGUAGES C CXX)
if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Use the 64-bit MSVC toolchain on Windows")
endif()
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_C_STANDARD 11)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
add_compile_options(/utf-8 /wd4819 /wd4828)
add_compile_definitions(WIN32 EZXML_NOMMAP _CRT_SECURE_NO_DEPRECATE _CRT_NONSTDC_NO_DEPRECATE
    $<$<COMPILE_LANGUAGE:C>:fseeko=fseek> $<$<COMPILE_LANGUAGE:C>:strcasecmp=_stricmp>)
include_directories(src/common src/rt rtx)
function(component target folder)
  set(files ${ARGN})
  list(TRANSFORM files PREPEND "src/${folder}/")
  if(target STREQUAL "rtrad" OR target STREQUAL "radiance" OR target STREQUAL "raycalls" OR target STREQUAL "next_gpu")
    add_library(${target} STATIC ${files})
  else()
    add_executable(${target} ${files})
    target_link_libraries(${target} PRIVATE rtrad)
    install(TARGETS ${target} RUNTIME DESTINATION bin)
  endif()
endfunction()
component(rtrad common
    addobjnotify.c badarg.c biggerlib.c bmalloc.c bmpfile.c bsdf.c bsdf_m.c
    bsdf_t.c byteswap.c caldefn.c calexpr.c calfunc.c calprnt.c ccolor.c
    ccyrgb.c chanvalue.c clip.c color.c colrops.c cone.c cvtcmd.c
    depthcodec.c dircode.c disk2square.c ealloc.c eputs.c erf.c error.c
    expandarg.c ezxml.c face.c falsecolor.c fdate.c fgetline.c fgetval.c
    fgetword.c fixargv0.c fltdepth.c font.c fputword.c free_os.c fropen.c
    fvect.c gethomedir.c getlibpath.c getpath.c header.c hilbert.c idmap.c
    image.c instance.c interp2d.c invmat4.c lamps.c linregr.c loadbsdf.c
    loadvars.c lookup.c mat4.c mesh.c modobject.c multisamp.c myhostname.c
    normcodec.c objset.c octree.c otypes.c paths.c plocate.c portio.c
    process.c quit.c readfargs.c readmesh.c readobj.c readoct.c resolu.c
    rexpr.c savestr.c savqstr.c sceneio.c spec_rgb.c tcos.c timegm.c
    tmapcolrs.c tmapluv.c tmesh.c tonemap.c triangulate.c urand.c urind.c
    wordfile.c words.c wputs.c xf.c zeroes.c win_process.c
    win_usleep.c strlcpy.c)
target_sources(rtrad PRIVATE rtx/child.cpp)
target_link_libraries(rtrad PUBLIC ws2_32)
component(radiance rt
    ambcomp.c ambient.c ambio.c aniso.c ashikhmin.c data.c daysim.c
    dielectric.c fprism.c freeobjmem.c func.c glass.c initotypes.c m_alias.c
    m_brdf.c m_bsdf.c m_clip.c m_direct.c m_mirror.c m_mist.c mx_data.c
    mx_func.c noise3.c normal.c o_cone.c o_face.c o_instance.c o_mesh.c
    p_data.c p_func.c pmap.c pmapamb.c pmapbias.c pmapcontrib.c pmapdata.c
    pmapdiag.c pmapio.c pmapmat.c pmapopt.c pmapparm.c pmaprand.c pmapray.c
    pmapsrc.c pmaptype.c pmcontrib2.c pmutil.c preload.c raytrace.c renderopts.c
    source.c sphere.c srcobstr.c srcsamp.c srcsupp.c t_data.c t_func.c
    text.c virtuals.c)
target_sources(radiance PRIVATE rtx/version.c)
target_link_libraries(radiance PUBLIC rtrad)
component(raycalls rt raycalls.c raypwin.c rayfifo.c)
target_link_libraries(raycalls PUBLIC radiance)

component(oconv ot bbox.c initotypes.c o_cone.c o_face.c o_instance.c oconv.c sphere.c writeoct.c)
component(obj2mesh ot cvmesh.c o_face.c obj2mesh.c wfconv.c writemesh.c)
component(getbbox ot bbox.c getbbox.c init2otypes.c readobj2.c)
foreach(t gensky gendaylit gendaymtx)
  component(${t} gen ${t}.c sun.c)
endforeach()
foreach(t genbox genblinds genprism xform genrev genworm gensurf genmarble genclock)
  component(${t} gen ${t}.c)
endforeach()
foreach(t vwrays getinfo)
  component(${t} util ${t}.c)
endforeach()
foreach(t pvalue pcomb pflip protate pextrem pcompos ra_ppm ra_bmp ra_rgbe ra_xyze)
  component(${t} px ${t}.c)
endforeach()
component(pfilt px pf2.c pf3.c pfilt.c)
foreach(t cnt ev histo rcalc rsplit tabfunc total)
  component(${t} cal ${t}.c)
endforeach()
component(rlam cal lam.c)

component(next_gpu ../rtx runtime.cpp scene.c)
target_include_directories(next_gpu PRIVATE ${CUDA_INCLUDE} ${OPTIX_INCLUDE})
target_link_libraries(next_gpu PUBLIC advapi32)
component(accelerad_gpu ../rtx check.cpp)
target_link_libraries(accelerad_gpu PRIVATE next_gpu)
target_include_directories(accelerad_gpu PRIVATE rtx)
component(accelerad_rtrace rt rtmain.c rtrace.c duphead.c persist.c)
component(accelerad_rpict rt rpmain.c rpict.c srcdraw.c duphead.c persist.c)
component(accelerad_rcontrib rt rcmain.c rcontrib.c rc2.c rc3.c)
component(accelerad_rfluxmtx util rfluxmtx.c)
target_link_libraries(accelerad_rtrace PRIVATE raycalls)
foreach(t accelerad_rtrace accelerad_rpict accelerad_rcontrib)
  target_link_libraries(${t} PRIVATE radiance next_gpu)
endforeach()
install(FILES LICENSE License.txt DESTINATION .)
install(DIRECTORY notices examples docs DESTINATION .)
install(FILES README.md README_zh.md Start.cmd Check-GPU.cmd Render-Example.cmd DESTINATION .)
file(GLOB_RECURSE sky_and_cal CONFIGURE_DEPENDS src/*.cal src/*.fnt src/*.xml)
install(FILES ${sky_and_cal} DESTINATION lib)

target_link_libraries(accelerad_rfluxmtx PRIVATE next_gpu)
install(FILES out/bin/engine.ptx out/bin/ambient.ptx DESTINATION bin)

component(AcceleradRT ../rtx viewer.cpp)
set_target_properties(AcceleradRT PROPERTIES WIN32_EXECUTABLE TRUE)
target_link_libraries(AcceleradRT PRIVATE user32 gdi32 comdlg32 shell32 comctl32)

component(rmtxop util rmtxop.c rmatrix.c cmbsdf.c cmatrix.c)
component(dctimestep util dctimestep.c cmbsdf.c cmatrix.c cmglare.c)
component(dcglare util dcglare.c cmbsdf.c cmatrix.c cmglare.c)
component(psign px psign.c)
foreach(t vwright glarendx rcollate wrapBSDF rcode_depth rcode_norm rcode_ident)
  component(${t} util ${t}.c)
endforeach()
component(mkpmap rt mkpmap.c)
target_link_libraries(mkpmap PRIVATE radiance)
component(pmapdump rt pmapdump.c)
target_link_libraries(pmapdump PRIVATE raycalls radiance)
