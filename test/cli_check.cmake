# cli_check.cmake — cross-platform CLI smoke assertions for ctest
# (script mode; no shell, no popen). Each case runs the built binary,
# captures stdout/rc, and compares against expected values.
#   cmake -DCLI=<path> -DCASE=<case> -DFILE=<fixture> -P cli_check.cmake
if(NOT CLI OR NOT CASE)
    message(FATAL_ERROR "CLI and CASE are required")
endif()

set(INPUT "title = \"demo\"\npi = 3.5\non = true\nat = 2026-10-09T12:00:00Z\nnan = nan\n")
file(WRITE "${CMAKE_BINARY_DIR}/cli_input.toml" "${INPUT}")

# Frame one JSON-RPC body for `teptris lsp` (Content-Length header). The
# body contains no raw newlines, so the byte length is the CMake string
# length on every platform; the header terminator is accepted as LF or
# CRLF by the server.
function(lsp_frame OUT MSG)
    string(LENGTH "${MSG}" MSG_LEN)
    set(${OUT} "Content-Length: ${MSG_LEN}\n\n${MSG}" PARENT_SCOPE)
endfunction()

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
elseif(CASE STREQUAL "lsp_session")
    set(M "")
    lsp_frame(F [=[{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"processId":null,"rootUri":null,"capabilities":{}}}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","method":"initialized","params":{}}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///lsp/session.toml","languageId":"toml","version":1,"text":"a = 1\nb =\nc = 2\nd =\n"}}}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","method":"textDocument/didChange","params":{"textDocument":{"uri":"file:///lsp/session.toml","version":2},"contentChanges":[{"text":"b=2\na=1\n"}]}}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","id":2,"method":"textDocument/formatting","params":{"textDocument":{"uri":"file:///lsp/session.toml"},"options":{"tabSize":4,"insertSpaces":true}}}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","method":"textDocument/didChange","params":{"textDocument":{"uri":"file:///lsp/session.toml","version":3},"contentChanges":[{"text":"[t]\nname = \"x\"\n"}]}}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","id":3,"method":"textDocument/rename","params":{"textDocument":{"uri":"file:///lsp/session.toml"},"position":{"line":1,"character":1},"newName":"label"}}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","id":4,"method":"textDocument/hover","params":{"textDocument":{"uri":"file:///lsp/session.toml"},"position":{"line":1,"character":1}}}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","id":5,"method":"textDocument/definition","params":{"textDocument":{"uri":"file:///lsp/session.toml"},"position":{"line":1,"character":1}}}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","id":6,"method":"shutdown"}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","method":"exit"}]=])
    string(APPEND M "${F}")
    file(WRITE "${CMAKE_BINARY_DIR}/cli_lsp_session.in" "${M}")
    execute_process(COMMAND "${CLI}" lsp
                    INPUT_FILE "${CMAKE_BINARY_DIR}/cli_lsp_session.in"
                    OUTPUT_VARIABLE OUT ERROR_VARIABLE ERR RESULT_VARIABLE RC)
    if(NOT RC EQUAL 0)
        message(FATAL_ERROR "lsp session rc=${RC} err=${ERR}")
    endif()
    if(NOT ERR STREQUAL "")
        message(FATAL_ERROR "lsp session must be silent on stderr: ${ERR}")
    endif()
    string(FIND "${OUT}" "Content-Length: " POS)
    if(NOT POS EQUAL 0)
        message(FATAL_ERROR "lsp session framing wrong: ${OUT}")
    endif()
    string(REPLACE "\r" "" OUT "${OUT}")
    set(WANTS
        [=["id":1,"result":{"capabilities":{"positionEncoding":"utf-16","textDocumentSync":{"openClose":true,"change":1},"documentFormattingProvider":true,"renameProvider":true,"definitionProvider":true,"hoverProvider":true},"serverInfo":{"name":"teptris",]=]
        [=["version":1,"diagnostics":[{"range":{"start":{"line":1,"character":3},"end":{"line":1,"character":3}},"severity":1,"source":"teptris","code":"parse","message":"expected value"},{"range":{"start":{"line":3,"character":3},"end":{"line":3,"character":3}},"severity":1,"source":"teptris","code":"parse","message":"expected value"}]}}]=]
        [=["version":2,"diagnostics":[]]=]
        [=["id":2,"result":[{"range":{"start":{"line":0,"character":0},"end":{"line":2,"character":0}},"newText":"b = 2\na = 1\n"}]}]=]
        [=["version":3,"diagnostics":[]]=]
        [=["id":3,"result":{"changes":{"file:///lsp/session.toml":[{"range":{"start":{"line":1,"character":0},"end":{"line":1,"character":4}},"newText":"label"}]}}}]=]
        [=["id":4,"result":{"contents":{"kind":"markdown","value":"`t.name`]=]
        [=["x\"\n```"},"range":{"start":{"line":1,"character":0},"end":{"line":1,"character":4}}}]=]
        [=["id":5,"result":{"uri":"file:///lsp/session.toml","range":{"start":{"line":1,"character":0},"end":{"line":1,"character":10}}}]=]
        [=["id":6,"result":null}]=]
    )
    foreach(WANT IN LISTS WANTS)
        string(FIND "${OUT}" "${WANT}" POS)
        if(POS EQUAL -1)
            message(FATAL_ERROR "lsp session missing [${WANT}]: ${OUT}")
        endif()
    endforeach()
elseif(CASE STREQUAL "lsp_schema")
    file(WRITE "${CMAKE_BINARY_DIR}/cli_lsp_schema.json"
         "{\"properties\":{\"pi\":{\"type\":\"integer\"}},\"required\":[\"name\"]}")
    file(TO_CMAKE_PATH "${CMAKE_BINARY_DIR}" BIN_FWD)
    set(SCHEMA_PATH "${BIN_FWD}/cli_lsp_schema.json")
    if(BIN_FWD MATCHES "^/")
        set(REL_URI "file://${BIN_FWD}/cli_lsp_rel.toml")
    else()
        set(REL_URI "file:///${BIN_FWD}/cli_lsp_rel.toml")
    endif()
    set(MSGDOC1 "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{\"uri\":\"file:///lsp/abs.toml\",\"languageId\":\"toml\",\"version\":1,\"text\":\"#:schema ${SCHEMA_PATH}\\npi = 3.5\\n\"}}}")
    set(MSGDOC2 "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{\"uri\":\"${REL_URI}\",\"languageId\":\"toml\",\"version\":1,\"text\":\"#:schema cli_lsp_schema.json\\npi = 3.5\\n\"}}}")
    set(M "")
    lsp_frame(F [=[{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"capabilities":{}}}]=])
    string(APPEND M "${F}")
    lsp_frame(F "${MSGDOC1}")
    string(APPEND M "${F}")
    lsp_frame(F "${MSGDOC2}")
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","id":2,"method":"shutdown"}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","method":"exit"}]=])
    string(APPEND M "${F}")
    file(WRITE "${CMAKE_BINARY_DIR}/cli_lsp_schema.in" "${M}")
    execute_process(COMMAND "${CLI}" lsp
                    INPUT_FILE "${CMAKE_BINARY_DIR}/cli_lsp_schema.in"
                    OUTPUT_VARIABLE OUT ERROR_VARIABLE ERR RESULT_VARIABLE RC)
    if(NOT RC EQUAL 0)
        message(FATAL_ERROR "lsp schema rc=${RC} err=${ERR}")
    endif()
    string(REPLACE "\r" "" OUT "${OUT}")
    set(WANTS
        [=["code":"schema","message":"missing required property 'name'"}]=]
        [=["range":{"start":{"line":1,"character":5},"end":{"line":1,"character":8}},"severity":1,"source":"teptris","code":"schema","message":"pi: expected a matching type, found float"}]=]
    )
    foreach(WANT IN LISTS WANTS)
        string(FIND "${OUT}" "${WANT}" POS)
        if(POS EQUAL -1)
            message(FATAL_ERROR "lsp schema missing [${WANT}]: ${OUT}")
        endif()
    endforeach()
    string(REGEX MATCHALL "expected a matching type, found float" HITS "${OUT}")
    list(LENGTH HITS NHITS)
    if(NOT NHITS EQUAL 2)
        message(FATAL_ERROR "lsp schema: both directives must validate (${NHITS}): ${OUT}")
    endif()
elseif(CASE STREQUAL "lsp_schema_cli")
    file(WRITE "${CMAKE_BINARY_DIR}/cli_lsp_schema.json"
         "{\"properties\":{\"pi\":{\"type\":\"integer\"}},\"required\":[\"name\"]}")
    set(M "")
    lsp_frame(F [=[{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"capabilities":{}}}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///lsp/cli.toml","languageId":"toml","version":1,"text":"pi = 3.5\n"}}}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","id":2,"method":"shutdown"}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","method":"exit"}]=])
    string(APPEND M "${F}")
    file(WRITE "${CMAKE_BINARY_DIR}/cli_lsp_schema_cli.in" "${M}")
    execute_process(COMMAND "${CLI}" lsp --schema
                            "${CMAKE_BINARY_DIR}/cli_lsp_schema.json"
                    INPUT_FILE "${CMAKE_BINARY_DIR}/cli_lsp_schema_cli.in"
                    OUTPUT_VARIABLE OUT ERROR_VARIABLE ERR RESULT_VARIABLE RC)
    if(NOT RC EQUAL 0)
        message(FATAL_ERROR "lsp --schema rc=${RC} err=${ERR}")
    endif()
    string(FIND "${OUT}" [=["code":"schema","message":"pi: expected a matching type, found float"}]=] POS)
    if(POS EQUAL -1)
        message(FATAL_ERROR "lsp --schema diagnostic missing: ${OUT}")
    endif()
elseif(CASE STREQUAL "lsp_bad_schema")
    file(WRITE "${CMAKE_BINARY_DIR}/cli_lsp_empty.in" "")
    execute_process(COMMAND "${CLI}" lsp --schema
                            "${CMAKE_BINARY_DIR}/cli_lsp_missing_schema.json"
                    INPUT_FILE "${CMAKE_BINARY_DIR}/cli_lsp_empty.in"
                    OUTPUT_VARIABLE OUT ERROR_VARIABLE ERR RESULT_VARIABLE RC)
    if(NOT RC EQUAL 2)
        message(FATAL_ERROR "lsp bad schema must rc=2: rc=${RC} err=${ERR}")
    endif()
    if(NOT ERR MATCHES "bad schema")
        message(FATAL_ERROR "lsp bad schema must explain: ${ERR}")
    endif()
    if(NOT OUT STREQUAL "")
        message(FATAL_ERROR "lsp bad schema wrote to stdout: ${OUT}")
    endif()
elseif(CASE STREQUAL "lsp_protocol")
    set(M "Content-Length: 5\n\n{bad}")
    lsp_frame(F [=[{"jsonrpc":"2.0","id":1,"method":"textDocument/hover","params":{"textDocument":{"uri":"file:///lsp/p.toml"},"position":{"line":0,"character":0}}}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","id":2,"method":"initialize","params":{"capabilities":{}}}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","id":3,"method":"teptris/nope"}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///lsp/p.toml","languageId":"toml","version":1,"text":"a = 1\n"}}}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","id":4,"method":"shutdown"}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","method":"exit"}]=])
    string(APPEND M "${F}")
    file(WRITE "${CMAKE_BINARY_DIR}/cli_lsp_protocol.in" "${M}")
    execute_process(COMMAND "${CLI}" lsp
                    INPUT_FILE "${CMAKE_BINARY_DIR}/cli_lsp_protocol.in"
                    OUTPUT_VARIABLE OUT ERROR_VARIABLE ERR RESULT_VARIABLE RC)
    if(NOT RC EQUAL 0)
        message(FATAL_ERROR "lsp protocol rc=${RC} err=${ERR}")
    endif()
    string(REPLACE "\r" "" OUT "${OUT}")
    set(WANTS
        [=[{"jsonrpc":"2.0","id":null,"error":{"code":-32700,"message":"Parse error"}}]=]
        [=["id":1,"error":{"code":-32002,"message":"Server not initialized"}]=]
        [=["id":3,"error":{"code":-32601,"message":"Method not found"}]=]
        [=["uri":"file:///lsp/p.toml","version":1,"diagnostics":[]]=]
        [=["id":4,"result":null}]=]
    )
    foreach(WANT IN LISTS WANTS)
        string(FIND "${OUT}" "${WANT}" POS)
        if(POS EQUAL -1)
            message(FATAL_ERROR "lsp protocol missing [${WANT}]: ${OUT}")
        endif()
    endforeach()
elseif(CASE STREQUAL "lsp_exit_no_shutdown")
    set(M "")
    lsp_frame(F [=[{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"capabilities":{}}}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","method":"exit"}]=])
    string(APPEND M "${F}")
    file(WRITE "${CMAKE_BINARY_DIR}/cli_lsp_exit.in" "${M}")
    execute_process(COMMAND "${CLI}" lsp
                    INPUT_FILE "${CMAKE_BINARY_DIR}/cli_lsp_exit.in"
                    OUTPUT_VARIABLE OUT ERROR_VARIABLE ERR RESULT_VARIABLE RC)
    if(NOT RC EQUAL 1)
        message(FATAL_ERROR "lsp exit without shutdown must rc=1: rc=${RC}")
    endif()
elseif(CASE STREQUAL "lsp_strict")
    set(M "")
    lsp_frame(F [=[{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"capabilities":{}}}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///lsp/s.toml","languageId":"toml","version":1,"text":"t = 07:32\n"}}}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","id":2,"method":"shutdown"}]=])
    string(APPEND M "${F}")
    lsp_frame(F [=[{"jsonrpc":"2.0","method":"exit"}]=])
    string(APPEND M "${F}")
    file(WRITE "${CMAKE_BINARY_DIR}/cli_lsp_strict.in" "${M}")
    execute_process(COMMAND "${CLI}" lsp --strict-toml-1-0
                    INPUT_FILE "${CMAKE_BINARY_DIR}/cli_lsp_strict.in"
                    OUTPUT_VARIABLE OUT ERROR_VARIABLE ERR RESULT_VARIABLE RC)
    if(NOT RC EQUAL 0)
        message(FATAL_ERROR "lsp strict rc=${RC} err=${ERR}")
    endif()
    if(NOT OUT MATCHES "\"code\":\"parse\",\"message\":\"seconds are required")
        message(FATAL_ERROR "lsp strict diagnostic missing: ${OUT}")
    endif()
else()
    message(FATAL_ERROR "unknown CASE ${CASE}")
endif()
