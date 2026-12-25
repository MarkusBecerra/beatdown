# Licence notices for the libraries linked into the beatdown executable.
#
# Every library below ends up inside the release binary, so its licence has to
# ship with it. vcpkg installs each port's licence text as
# <installed>/<triplet>/share/<port>/copyright; `cmake --install` copies those
# into licenses/<port>.txt next to the executable, and writes
# THIRD-PARTY-NOTICES.txt with the exact version of each library.
#
# The lists are kept by hand on purpose. Configuring fails if a listed port is
# missing, and warns about any installed port that is on neither list, so a new
# dependency can't slip into a release without someone deciding about its licence.

# Port name, then the licence it is shipped under (vcpkg's own metadata, except
# FFmpeg, whose port leaves it blank: built without --enable-gpl it is LGPL).
set(BEATDOWN_LGPL_PORTS
  ffmpeg     "LGPL-2.1-or-later"
  libsndfile "LGPL-2.1-or-later"
  mp3lame    "LGPL-2.0-only"
  mpg123     "LGPL-2.1-or-later"
)
set(BEATDOWN_BSD_PORTS
  cli11      "BSD-3-Clause"
  libflac    "BSD-3-Clause"
  libogg     "BSD-3-Clause"
  libvorbis  "BSD-3-Clause"
  opus       "BSD-3-Clause"
  nlohmann-json "MIT"
  curl       "curl AND ISC AND BSD-3-Clause"
  zlib       "Zlib"
)
if(NOT WIN32)   # on Windows, curl uses the system's TLS
  list(APPEND BEATDOWN_BSD_PORTS openssl "Apache-2.0")
endif()
# Installed by vcpkg but never linked into the executable.
set(BEATDOWN_BUILD_ONLY_PORTS catch2 ffmpeg-bin2c pkgconf)

function(_beatdown_port_version port out_var)
  set(spdx "${_beatdown_share}/${port}/vcpkg.spdx.json")
  set(version "unknown")
  if(EXISTS "${spdx}")
    file(READ "${spdx}" json)
    string(JSON version ERROR_VARIABLE err GET "${json}" packages 0 versionInfo)
    if(err)
      set(version "unknown")
    endif()
  endif()
  set(${out_var} "${version}" PARENT_SCOPE)
endfunction()

function(_beatdown_notice_lines pairs out_var)
  set(lines "")
  while(pairs)
    list(POP_FRONT pairs port licence)
    set(copyright "${_beatdown_share}/${port}/copyright")
    if(NOT EXISTS "${copyright}")
      message(FATAL_ERROR
        "No licence file for '${port}' at ${copyright}. "
        "If beatdown no longer links ${port}, remove it from cmake/ThirdPartyLicenses.cmake.")
    endif()
    install(FILES "${copyright}" DESTINATION licenses RENAME "${port}.txt")
    _beatdown_port_version(${port} version)
    string(APPEND lines "  ${port} ${version} (${licence}), licenses/${port}.txt\n")
  endwhile()
  set(${out_var} "${lines}" PARENT_SCOPE)
endfunction()

function(beatdown_install_licenses)
  if(NOT DEFINED VCPKG_INSTALLED_DIR OR NOT DEFINED VCPKG_TARGET_TRIPLET)
    message(STATUS "Not built through vcpkg: release licence notices are not installed")
    return()
  endif()
  set(_beatdown_share "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share")

  # A GPL FFmpeg would make the whole executable GPL. The port picks the
  # licence file from FFmpeg's configure output, so check what it picked.
  file(STRINGS "${_beatdown_share}/ffmpeg/copyright" ffmpeg_gpl LIMIT_COUNT 1
       REGEX "^[ \t]*GNU GENERAL PUBLIC LICENSE")
  if(ffmpeg_gpl)
    message(FATAL_ERROR "FFmpeg was built under the GPL; beatdown ships only an LGPL FFmpeg")
  endif()

  _beatdown_notice_lines("${BEATDOWN_LGPL_PORTS}" BEATDOWN_LGPL_LINES)
  _beatdown_notice_lines("${BEATDOWN_BSD_PORTS}" BEATDOWN_BSD_LINES)

  # Anything else vcpkg installed for this triplet needs a decision.
  set(known ${BEATDOWN_BUILD_ONLY_PORTS})
  foreach(pairs IN ITEMS BEATDOWN_LGPL_PORTS BEATDOWN_BSD_PORTS)
    set(remaining ${${pairs}})
    while(remaining)
      list(POP_FRONT remaining port licence)
      list(APPEND known ${port})
    endwhile()
  endforeach()
  file(GLOB installed LIST_DIRECTORIES true RELATIVE "${_beatdown_share}" "${_beatdown_share}/*")
  foreach(port IN LISTS installed)
    if(port MATCHES "^vcpkg-" OR port IN_LIST known OR NOT EXISTS "${_beatdown_share}/${port}/copyright")
      continue()
    endif()
    message(WARNING
      "vcpkg installed '${port}', which cmake/ThirdPartyLicenses.cmake doesn't know about. "
      "If it ends up in the executable, add it to the LGPL or BSD list; otherwise to BEATDOWN_BUILD_ONLY_PORTS.")
  endforeach()

  set(BEATDOWN_VERSION "${PROJECT_VERSION}")
  configure_file("${PROJECT_SOURCE_DIR}/packaging/THIRD-PARTY-NOTICES.txt.in"
                 "${PROJECT_BINARY_DIR}/THIRD-PARTY-NOTICES.txt" @ONLY)
  install(FILES "${PROJECT_BINARY_DIR}/THIRD-PARTY-NOTICES.txt" DESTINATION .)
endfunction()
