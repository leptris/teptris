# cli_check.cmake — cross-platform CLI smoke assertions for ctest
# (script mode; no shell, no popen). Each case runs the built binary,
# captures stdout/rc, and compares against expected values.
#   cmake -DCLI=<path> -DCASE=<case> -DFILE=<fixture> -P cli_check.cmake
if(NOT CLI OR NOT CASE)
    message(FATAL_ERROR "CLI and CASE are required")
endif()

set(INPUT "title = \"demo\"\npi = 3.5\non = true\nat = 2026-10-09T12:00:00Z\nnan = nan\n")
file(WRITE "${CMAKE_BINARY_DIR}/cli_input.toml" "${INPUT}")

if(CASE STREQUAL "version")
    execute_process(COMMAND "${CLI}" version OUTPUT_VARIABLE OUT
                    RESULT_VARIABLE RC OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT RC EQUAL 0 OR NOT OUT MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
        message(FATAL_ERROR "version: rc=${RC} out=${OUT}")
    endif()
elseif(CASE STREQUAL "to_json_natural")
    execute_process(COMMAND "${CLI}" to-json --natural "${CMAKE_BINARY_DIR}/cli_input.toml"
                    OUTPUT_VARIABLE OUT RESULT_VARIABLE RC)
    if(NOT RC EQUAL 0)
        message(FATAL_ERROR "to-json --natural: rc=${RC}")
    endif()
    if(NOT OUT MATCHES "\"pi\":3\\.5" OR NOT OUT MATCHES "\"on\":true"
       OR NOT OUT MATCHES "\"at\":\"2026-10-09T12:00:00Z\""
       OR NOT OUT MATCHES "\"nan\":null" OR NOT OUT MATCHES "\"title\":\"demo\"")
        message(FATAL_ERROR "natural shape wrong: ${OUT}")
    endif()
    if(OUT MATCHES "\"type\"")
        message(FATAL_ERROR "natural output must not carry conformance tags: ${OUT}")
    endif()
elseif(CASE STREQUAL "to_json_conformance")
    execute_process(COMMAND "${CLI}" to-json "${CMAKE_BINARY_DIR}/cli_input.toml"
                    OUTPUT_VARIABLE OUT RESULT_VARIABLE RC)
    if(NOT RC EQUAL 0)
        message(FATAL_ERROR "to-json: rc=${RC}")
    endif()
    if(NOT OUT MATCHES "\"type\":\"float\"")
        message(FATAL_ERROR "conformance dialect missing tags: ${OUT}")
    endif()
elseif(CASE STREQUAL "natural_rejects_on_format")
    execute_process(COMMAND "${CLI}" format --natural
                    OUTPUT_VARIABLE OUT ERROR_VARIABLE ERR RESULT_VARIABLE RC)
    if(RC EQUAL 0)
        message(FATAL_ERROR "format --natural must be rejected (rc=2)")
    endif()
elseif(CASE STREQUAL "set_preserves_formatting")
    file(WRITE "${CMAKE_BINARY_DIR}/cli_set.toml"
         "# conf\nversion = \"1.2.3\"  # keep\n[serve]\nport = 8080\n"
         "inline = {a = 1}\n")
    execute_process(COMMAND "${CLI}" set
                            "${CMAKE_BINARY_DIR}/cli_set.toml"
                            serve.port 9090
                    RESULT_VARIABLE RC)
    if(NOT RC EQUAL 0)
        message(FATAL_ERROR "set: rc=${RC}")
    endif()
    file(READ "${CMAKE_BINARY_DIR}/cli_set.toml" GOT)
    if(NOT GOT MATCHES "port = 9090" OR NOT GOT MATCHES "# conf"
       OR NOT GOT MATCHES "# keep")
        message(FATAL_ERROR "set lost formatting: ${GOT}")
    endif()
elseif(CASE STREQUAL "set_string_and_missing")
    # write the same base file preserves_formatting uses: ctest runs
    # cases in parallel, so no case may consume another's state
    file(WRITE "${CMAKE_BINARY_DIR}/cli_set.toml"
         "# conf\nversion = \"1.2.3\"  # keep\n[serve]\nport = 8080\n"
         "inline = {a = 1}\n")
    execute_process(COMMAND "${CLI}" set
                            "${CMAKE_BINARY_DIR}/cli_set.toml"
                            version "\"2.0.0\""
                    RESULT_VARIABLE RC)
    if(NOT RC EQUAL 0)
        message(FATAL_ERROR "set string: rc=${RC}")
    endif()
    file(READ "${CMAKE_BINARY_DIR}/cli_set.toml" GOT)
    if(NOT GOT MATCHES "version = \"2.0.0\"")
        message(FATAL_ERROR "set string lost: ${GOT}")
    endif()
    execute_process(COMMAND "${CLI}" set
                            "${CMAKE_BINARY_DIR}/cli_set.toml"
                            no.such.key 1
                    OUTPUT_VARIABLE OUT ERROR_VARIABLE ERR RESULT_VARIABLE RC)
    if(NOT RC EQUAL 1)
        message(FATAL_ERROR "set missing key must rc=1: rc=${RC}")
    endif()
    execute_process(COMMAND "${CLI}" set
                            "${CMAKE_BINARY_DIR}/cli_set.toml"
                            serve.inline "{b = 2}"
                    RESULT_VARIABLE RC)
    if(NOT RC EQUAL 0)
        message(FATAL_ERROR "set inline target must succeed (v2): rc=${RC}")
    endif()
    file(READ "${CMAKE_BINARY_DIR}/cli_set.toml" GOT)
    if(NOT GOT MATCHES "inline = \\{b = 2\\}")
        message(FATAL_ERROR "set inline lost: ${GOT}")
    endif()
elseif(CASE STREQUAL "get_query")
    execute_process(COMMAND "${CLI}" get "${CMAKE_BINARY_DIR}/cli_input.toml" pi
                    OUTPUT_VARIABLE OUT ERROR_VARIABLE ERR RESULT_VARIABLE RC
                    OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT RC EQUAL 0 OR NOT OUT STREQUAL "3.5")
        message(FATAL_ERROR "get pi: rc=${RC} out=${OUT} err=${ERR}")
    endif()
    execute_process(COMMAND "${CLI}" get "${CMAKE_BINARY_DIR}/cli_input.toml"
                            at --raw
                    OUTPUT_VARIABLE OUT RESULT_VARIABLE RC
                    OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT RC EQUAL 0 OR NOT OUT STREQUAL "2026-10-09T12:00:00Z")
        message(FATAL_ERROR "get --raw at: rc=${RC} out=${OUT}")
    endif()
    execute_process(COMMAND "${CLI}" get "${CMAKE_BINARY_DIR}/cli_input.toml"
                            missing
                    OUTPUT_VARIABLE OUT ERROR_VARIABLE ERR RESULT_VARIABLE RC)
    if(NOT RC EQUAL 1)
        message(FATAL_ERROR "get missing must rc=1: rc=${RC}")
    endif()
    execute_process(COMMAND "${CLI}" get "${CMAKE_BINARY_DIR}/cli_input.toml"
                            "a..b"
                    OUTPUT_VARIABLE OUT ERROR_VARIABLE ERR RESULT_VARIABLE RC)
    if(NOT RC EQUAL 2)
        message(FATAL_ERROR "get malformed must rc=2: rc=${RC}")
    endif()
elseif(CASE STREQUAL "diagnostics_query")
    execute_process(COMMAND "${CLI}" diagnostics
                            "${CMAKE_BINARY_DIR}/cli_input.toml"
                    OUTPUT_VARIABLE OUT ERROR_VARIABLE ERR RESULT_VARIABLE RC)
    if(NOT RC EQUAL 0 OR NOT OUT STREQUAL "")
        message(FATAL_ERROR "diagnostics valid: rc=${RC} out=${OUT}")
    endif()
    file(WRITE "${CMAKE_BINARY_DIR}/cli_diag_bad.toml" "a = 1\nb =\nc = 2\n")
    # the JSON byte offsets depend on the line ending file(WRITE) produced
    # (CRLF on Windows), so derive the expected offset from the raw file
    # bytes (HEX avoids CMake's newline normalization): the error sits
    # right after "b ="
    file(READ "${CMAKE_BINARY_DIR}/cli_diag_bad.toml" DIAG_HEX HEX)
    string(FIND "${DIAG_HEX}" "62203d" DIAG_HEX_POS)
    if(DIAG_HEX_POS EQUAL -1)
        message(FATAL_ERROR "diagnostics fixture mismatch: ${DIAG_HEX}")
    endif()
    math(EXPR DIAG_OFF "${DIAG_HEX_POS} / 2 + 3")
    execute_process(COMMAND "${CLI}" diagnostics
                            "${CMAKE_BINARY_DIR}/cli_diag_bad.toml"
                    OUTPUT_VARIABLE OUT RESULT_VARIABLE RC
                    OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT RC EQUAL 1 OR NOT OUT STREQUAL "2:4: expected value")
        message(FATAL_ERROR "diagnostics bad: rc=${RC} out=${OUT}")
    endif()
    execute_process(COMMAND "${CLI}" diagnostics
                            "${CMAKE_BINARY_DIR}/cli_diag_bad.toml" --json
                    OUTPUT_VARIABLE OUT RESULT_VARIABLE RC
                    OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT RC EQUAL 1 OR NOT OUT MATCHES
       "\"status\":2,\"line\":2,\"column\":4,\"message\":\"expected value\",\"start\":${DIAG_OFF},\"end\":${DIAG_OFF}")
        message(FATAL_ERROR "diagnostics json: rc=${RC} out=${OUT}")
    endif()
    file(WRITE "${CMAKE_BINARY_DIR}/cli_diag_11.toml" "t = 07:32\n")
    execute_process(COMMAND "${CLI}" diagnostics
                            "${CMAKE_BINARY_DIR}/cli_diag_11.toml"
                    RESULT_VARIABLE RC)
    if(NOT RC EQUAL 0)
        message(FATAL_ERROR "diagnostics 1.1 default: rc=${RC}")
    endif()
    execute_process(COMMAND "${CLI}" diagnostics --strict-toml-1-0
                            "${CMAKE_BINARY_DIR}/cli_diag_11.toml"
                    RESULT_VARIABLE RC)
    if(NOT RC EQUAL 1)
        message(FATAL_ERROR "diagnostics strict must rc=1: rc=${RC}")
    endif()
elseif(CASE STREQUAL "sourcemap_query")
    execute_process(COMMAND "${CLI}" sourcemap
                            "${CMAKE_BINARY_DIR}/cli_input.toml"
                    OUTPUT_VARIABLE OUT RESULT_VARIABLE RC)
    if(NOT RC EQUAL 0 OR NOT OUT MATCHES "keyvalue"
       OR NOT OUT MATCHES "\ttitle")
        message(FATAL_ERROR "sourcemap plain: rc=${RC} out=${OUT}")
    endif()
    execute_process(COMMAND "${CLI}" sourcemap --json
                            "${CMAKE_BINARY_DIR}/cli_input.toml"
                    OUTPUT_VARIABLE OUT RESULT_VARIABLE RC
                    OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT RC EQUAL 0 OR NOT OUT MATCHES "\"kind\":\"keyvalue\""
       OR NOT OUT MATCHES "\"key\":\"title\"")
        message(FATAL_ERROR "sourcemap json: rc=${RC} out=${OUT}")
    endif()
    execute_process(COMMAND "${CLI}" sourcemap
                    OUTPUT_VARIABLE OUT ERROR_VARIABLE ERR RESULT_VARIABLE RC)
    if(NOT RC EQUAL 2)
        message(FATAL_ERROR "sourcemap missing file must rc=2: rc=${RC}")
    endif()
elseif(CASE STREQUAL "remove_table_query")
    file(WRITE "${CMAKE_BINARY_DIR}/cli_remove.toml"
         "title = \"demo\"\n[owner]\nname = \"t\"\n")
    execute_process(COMMAND "${CLI}" remove-table
                            "${CMAKE_BINARY_DIR}/cli_remove.toml" owner
                    RESULT_VARIABLE RC)
    if(NOT RC EQUAL 0)
        message(FATAL_ERROR "remove-table: rc=${RC}")
    endif()
    file(READ "${CMAKE_BINARY_DIR}/cli_remove.toml" GOT)
    if(NOT GOT MATCHES "title = \"demo\"" OR GOT MATCHES "\\[owner\\]")
        message(FATAL_ERROR "remove-table wrong result: ${GOT}")
    endif()
    execute_process(COMMAND "${CLI}" remove-table
                            "${CMAKE_BINARY_DIR}/cli_remove.toml" owner
                    RESULT_VARIABLE RC)
    if(NOT RC EQUAL 1)
        message(FATAL_ERROR "remove-table missing must rc=1: rc=${RC}")
    endif()
    execute_process(COMMAND "${CLI}" remove-table
                            "${CMAKE_BINARY_DIR}/cli_remove.toml" "a..b"
                    RESULT_VARIABLE RC)
    if(NOT RC EQUAL 2)
        message(FATAL_ERROR "remove-table malformed must rc=2: rc=${RC}")
    endif()
elseif(CASE STREQUAL "rename_key_query")
    file(WRITE "${CMAKE_BINARY_DIR}/cli_rename.toml"
         "title = \"demo\"\n[owner]\nname = \"t\"\n")
    execute_process(COMMAND "${CLI}" rename-key
                            "${CMAKE_BINARY_DIR}/cli_rename.toml" owner
                            name label
                    RESULT_VARIABLE RC)
    if(NOT RC EQUAL 0)
        message(FATAL_ERROR "rename-key: rc=${RC}")
    endif()
    file(READ "${CMAKE_BINARY_DIR}/cli_rename.toml" GOT)
    if(NOT GOT MATCHES "label = \"t\"" OR GOT MATCHES "name = ")
        message(FATAL_ERROR "rename-key wrong result: ${GOT}")
    endif()
    execute_process(COMMAND "${CLI}" rename-key
                            "${CMAKE_BINARY_DIR}/cli_rename.toml" owner
                            name again
                    RESULT_VARIABLE RC)
    if(NOT RC EQUAL 1)
        message(FATAL_ERROR "rename-key missing must rc=1: rc=${RC}")
    endif()
    file(WRITE "${CMAKE_BINARY_DIR}/cli_rename_col.toml"
         "[t]\na = 1\nb = 2\n")
    execute_process(COMMAND "${CLI}" rename-key
                            "${CMAKE_BINARY_DIR}/cli_rename_col.toml" t a b
                    RESULT_VARIABLE RC)
    if(NOT RC EQUAL 2)
        message(FATAL_ERROR "rename-key collision must rc=2: rc=${RC}")
    endif()
elseif(CASE STREQUAL "validate_schema_ok")
    file(WRITE "${CMAKE_BINARY_DIR}/cli_schema_ok.json"
         "{\"properties\":{\"pi\":{\"type\":\"number\"}},\"required\":[\"pi\"]}")
    execute_process(COMMAND "${CLI}" validate --schema
                            "${CMAKE_BINARY_DIR}/cli_schema_ok.json"
                            "${CMAKE_BINARY_DIR}/cli_input.toml"
                    OUTPUT_VARIABLE OUT ERROR_VARIABLE ERR RESULT_VARIABLE RC)
    if(NOT RC EQUAL 0)
        message(FATAL_ERROR "validate schema ok: rc=${RC} err=${ERR}")
    endif()
    if(NOT OUT STREQUAL "")
        message(FATAL_ERROR "validate schema ok must be silent: ${OUT}")
    endif()
elseif(CASE STREQUAL "validate_schema_invalid")
    file(WRITE "${CMAKE_BINARY_DIR}/cli_schema_badtype.json"
         "{\"properties\":{\"pi\":{\"type\":\"integer\"}}}")
    execute_process(COMMAND "${CLI}" validate --schema
                            "${CMAKE_BINARY_DIR}/cli_schema_badtype.json"
                            "${CMAKE_BINARY_DIR}/cli_input.toml"
                    OUTPUT_VARIABLE OUT ERROR_VARIABLE ERR RESULT_VARIABLE RC)
    if(NOT RC EQUAL 1)
        message(FATAL_ERROR "validate schema invalid: rc=${RC}")
    endif()
    if(NOT ERR MATCHES "\"path\":\"pi\"")
        message(FATAL_ERROR "invalid must list the error: ${ERR}")
    endif()
elseif(CASE STREQUAL "validate_schema_bad")
    file(WRITE "${CMAKE_BINARY_DIR}/cli_schema_broken.json" "{\"nope\":")
    execute_process(COMMAND "${CLI}" validate --schema
                            "${CMAKE_BINARY_DIR}/cli_schema_broken.json"
                            "${CMAKE_BINARY_DIR}/cli_input.toml"
                    OUTPUT_VARIABLE OUT ERROR_VARIABLE ERR RESULT_VARIABLE RC)
    if(NOT RC EQUAL 2)
        message(FATAL_ERROR "bad schema must rc=2: rc=${RC}")
    endif()
    if(NOT ERR MATCHES "bad schema")
        message(FATAL_ERROR "bad schema must explain: ${ERR}")
    endif()
else()
    message(FATAL_ERROR "unknown CASE ${CASE}")
endif()
