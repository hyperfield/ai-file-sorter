# The vcpkg Tesseract port supplies the engine but no recognition models.
# Use the same pinned fast models as the standard Homebrew installation.
function(aifs_download_ocr_data directory filename sha256)
    file(MAKE_DIRECTORY "${directory}")
    set(destination "${directory}/${filename}")
    if(EXISTS "${destination}")
        file(SHA256 "${destination}" current_hash)
        if(current_hash STREQUAL sha256)
            return()
        endif()
    endif()
    message(STATUS "Fetching Tesseract OCR data: ${filename}")
    file(DOWNLOAD
        "https://raw.githubusercontent.com/tesseract-ocr/tessdata_fast/4.1.0/${filename}"
        "${destination}.download"
        EXPECTED_HASH "SHA256=${sha256}"
        TLS_VERIFY ON
        TIMEOUT 120
        INACTIVITY_TIMEOUT 30
        STATUS download_status)
    list(GET download_status 0 download_code)
    if(NOT download_code EQUAL 0)
        message(FATAL_ERROR "Could not download ${filename}: ${download_status}. Set AIFS_TESSDATA_DIR to an existing tessdata directory for offline builds.")
    endif()
    file(RENAME "${destination}.download" "${destination}")
endfunction()

function(aifs_prepare_ocr_data directory)
    aifs_download_ocr_data("${directory}" eng.traineddata
        7d4322bd2a7749724879683fc3912cb542f19906c83bcc1a52132556427170b2)
    aifs_download_ocr_data("${directory}" osd.traineddata
        9cf5d576fcc47564f11265841e5ca839001e7e6f38ff7f7aacf46d15a96b00ff)
    aifs_download_ocr_data("${directory}" LICENSE
        cfc7749b96f63bd31c3c42b5c471bf756814053e847c10f3eb003417bc523d30)
endfunction()
