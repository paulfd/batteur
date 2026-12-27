# Generates BundledBeatsData.cpp containing all beats/*.json files embedded as
# chunked C++ string literals (each chunk <= 16000 bytes to stay under MSVC's
# 16380-byte string literal limit).
#
# Usage:
#   cmake -DBEATS_DIR=<path/to/beats> -DOUTPUT_FILE=<path/to/BundledBeatsData.cpp> -P EmbedBeats.cmake

if(NOT DEFINED BEATS_DIR OR NOT DEFINED OUTPUT_FILE)
    message(FATAL_ERROR "BEATS_DIR and OUTPUT_FILE must be defined")
endif()

function(_batteur_escape_cpp out_var text)
    string(REPLACE "\\" "\\\\" _s "${text}")
    string(REPLACE "\"" "\\\"" _s "${_s}")
    string(REPLACE "\r" "" _s "${_s}")
    string(REPLACE "\n" "\\n" _s "${_s}")
    set(${out_var} "${_s}" PARENT_SCOPE)
endfunction()

function(_batteur_family_of_group out_var group)
    if(group STREQUAL "Funk" OR group STREQUAL "Hip-Hop")
        set(_fam "Funk and hip-hop")
    elseif(group STREQUAL "Blues" OR group STREQUAL "Jazz")
        set(_fam "Jazz and blues")
    elseif(group STREQUAL "Afro-Cuban" OR group STREQUAL "Afrobeat" OR group STREQUAL "Latin" OR group STREQUAL "Reggae")
        set(_fam "Latin, Afro and reggae")
    elseif(group STREQUAL "Dance" OR group STREQUAL "Pop")
        set(_fam "Pop and dance")
    elseif(group STREQUAL "Ballad" OR group STREQUAL "Punk" OR group STREQUAL "Rock")
        set(_fam "Rock and punk")
    elseif(group STREQUAL "Gospel" OR group STREQUAL "Soul")
        set(_fam "Soul and gospel")
    elseif(group STREQUAL "")
        set(_fam "Other")
    else()
        set(_fam "${group}")
    endif()
    set(${out_var} "${_fam}" PARENT_SCOPE)
endfunction()

function(_batteur_json_string out_var json key default_val)
    string(JSON _val ERROR_VARIABLE _err GET "${json}" "${key}")
    if(_err)
        set(${out_var} "${default_val}" PARENT_SCOPE)
    else()
        set(${out_var} "${_val}" PARENT_SCOPE)
    endif()
endfunction()

file(GLOB BEAT_FILES "${BEATS_DIR}/*.json")
list(SORT BEAT_FILES)

set(ARRAY_DECLS "")
set(BEAT_ENTRIES "")
set(INDEX 0)

foreach(BEAT_FILE IN LISTS BEAT_FILES)
    get_filename_component(BEAT_ID "${BEAT_FILE}" NAME)
    get_filename_component(BEAT_STEM "${BEAT_FILE}" NAME_WE)
    file(READ "${BEAT_FILE}" RAW_JSON)
    # Normalize CRLF to LF for deterministic byte length across platforms
    string(REPLACE "\r\n" "\n" RAW_JSON "${RAW_JSON}")
    string(LENGTH "${RAW_JSON}" JSON_LEN)

    _batteur_json_string(BEAT_NAME "${RAW_JSON}" "name" "${BEAT_STEM}")
    _batteur_json_string(BEAT_GROUP "${RAW_JSON}" "group" "Other")
    _batteur_json_string(BEAT_BPM "${RAW_JSON}" "bpm" "120")
    _batteur_json_string(BEAT_AUTHOR "${RAW_JSON}" "author" "")
    _batteur_json_string(BEAT_LICENSE "${RAW_JSON}" "license" "")
    _batteur_json_string(BEAT_SOURCE "${RAW_JSON}" "source" "")
    _batteur_json_string(BEAT_COMMENT "${RAW_JSON}" "comment" "")

    # Time signature: check signature array or quarters_per_bar
    set(TIME_NUM 4)
    set(TIME_DENOM 4)
    string(JSON _sig_type ERROR_VARIABLE _has_sig_err TYPE "${RAW_JSON}" "signature")
    if(NOT _has_sig_err AND _sig_type STREQUAL "ARRAY")
        string(JSON TIME_NUM ERROR_VARIABLE _e1 GET "${RAW_JSON}" "signature" 0)
        string(JSON TIME_DENOM ERROR_VARIABLE _e2 GET "${RAW_JSON}" "signature" 1)
        if(_e1 OR _e2)
            set(TIME_NUM 4)
            set(TIME_DENOM 4)
        endif()
    else()
        string(JSON _qpb ERROR_VARIABLE _qpb_err GET "${RAW_JSON}" "quarters_per_bar")
        if(NOT _qpb_err)
            set(TIME_NUM "${_qpb}")
            set(TIME_DENOM 4)
        endif()
    endif()

    _batteur_family_of_group(BEAT_FAMILY "${BEAT_GROUP}")

    string(APPEND ARRAY_DECLS "static const char kBeatJson_${INDEX}[] =\n")
    set(CHUNK_SIZE 4000)
    set(POS 0)
    while(POS LESS JSON_LEN)
        math(EXPR REMAIN "${JSON_LEN} - ${POS}")
        if(REMAIN GREATER CHUNK_SIZE)
            set(LEN ${CHUNK_SIZE})
        else()
            set(LEN ${REMAIN})
        endif()
        string(SUBSTRING "${RAW_JSON}" ${POS} ${LEN} CHUNK)
        _batteur_escape_cpp(ESCAPED_CHUNK "${CHUNK}")
        string(APPEND ARRAY_DECLS "    \"${ESCAPED_CHUNK}\"\n")
        math(EXPR POS "${POS} + ${LEN}")
    endwhile()
    string(APPEND ARRAY_DECLS ";\n\n")

    _batteur_escape_cpp(ESC_ID "${BEAT_ID}")
    _batteur_escape_cpp(ESC_NAME "${BEAT_NAME}")
    _batteur_escape_cpp(ESC_GROUP "${BEAT_GROUP}")
    _batteur_escape_cpp(ESC_FAMILY "${BEAT_FAMILY}")
    _batteur_escape_cpp(ESC_AUTHOR "${BEAT_AUTHOR}")
    _batteur_escape_cpp(ESC_LICENSE "${BEAT_LICENSE}")
    _batteur_escape_cpp(ESC_SOURCE "${BEAT_SOURCE}")
    _batteur_escape_cpp(ESC_COMMENT "${BEAT_COMMENT}")

    # Ensure bpm is a valid float literal
    if(NOT BEAT_BPM MATCHES "^[0-9]+(\\.[0-9]+)?$")
        set(BEAT_BPM "120")
    endif()
    if(BEAT_BPM MATCHES "\\.")
        set(BPM_LIT "${BEAT_BPM}f")
    else()
        set(BPM_LIT "${BEAT_BPM}.0f")
    endif()

    # Ensure time signature integers are valid
    if(NOT TIME_NUM MATCHES "^[0-9]+$")
        set(TIME_NUM "4")
    endif()
    if(NOT TIME_DENOM MATCHES "^[0-9]+$")
        set(TIME_DENOM "4")
    endif()

    string(APPEND BEAT_ENTRIES
        "    { \"${ESC_ID}\", \"${ESC_NAME}\", \"${ESC_GROUP}\", \"${ESC_FAMILY}\", "
        "${BPM_LIT}, ${TIME_NUM}, ${TIME_DENOM}, "
        "\"${ESC_AUTHOR}\", \"${ESC_LICENSE}\", \"${ESC_SOURCE}\", \"${ESC_COMMENT}\", "
        "kBeatJson_${INDEX}, sizeof(kBeatJson_${INDEX}) - 1 },\n"
    )

    math(EXPR INDEX "${INDEX} + 1")
endforeach()

set(GENERATED "// Auto-generated by cmake/EmbedBeats.cmake. Do not edit.\n")
string(APPEND GENERATED "#include \"BundledBeats.h\"\n")
string(APPEND GENERATED "#include <algorithm>\n\n")
string(APPEND GENERATED "namespace batteur::plugin {\nnamespace {\n\n")
string(APPEND GENERATED "${ARRAY_DECLS}")
string(APPEND GENERATED "} // namespace\n\n")
string(APPEND GENERATED "const std::vector<BundledBeat>& bundledBeats()\n{\n")
string(APPEND GENERATED "    static const std::vector<BundledBeat> kBeats = {\n")
string(APPEND GENERATED "${BEAT_ENTRIES}")
string(APPEND GENERATED "    };\n")
string(APPEND GENERATED "    return kBeats;\n}\n\n")
string(APPEND GENERATED "const BundledBeat* findBundledBeat(std::string_view id)\n{\n")
string(APPEND GENERATED "    const auto& beats = bundledBeats();\n")
string(APPEND GENERATED "    const auto it = std::find_if(beats.begin(), beats.end(), [id](const BundledBeat& beat) {\n")
string(APPEND GENERATED "        return id == beat.id;\n")
string(APPEND GENERATED "    });\n")
string(APPEND GENERATED "    return it != beats.end() ? &*it : nullptr;\n}\n\n")
string(APPEND GENERATED "} // namespace batteur::plugin\n")

get_filename_component(OUT_DIR "${OUTPUT_FILE}" DIRECTORY)
file(MAKE_DIRECTORY "${OUT_DIR}")
file(WRITE "${OUTPUT_FILE}" "${GENERATED}")
