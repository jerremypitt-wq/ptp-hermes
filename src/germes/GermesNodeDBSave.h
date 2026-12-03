#pragma once

// Verify the encoded NodeDB temp file before replacing nodes.proto. Other
// Meshtastic preference files retain their own existing save behaviour.
#include "germes/GermesAtomicFile.h"
#include <pb_encode.h>

namespace GermesNodeDBSave {

inline bool writeCallback(pb_ostream_t *stream, const pb_byte_t *bytes, size_t count)
{
    return static_cast<GermesAtomicFile::CheckedTemp *>(stream->state)->write(bytes, count);
}

inline bool compareCallback(pb_ostream_t *stream, const pb_byte_t *bytes, size_t count)
{
    return static_cast<GermesAtomicFile::CheckedTemp *>(stream->state)->compare(bytes, count);
}

inline bool save(const char *path, size_t encodedSize, const pb_msgdesc_t *fields, const void *message)
{
    if (!fields || !message)
        return false;
    GermesAtomicFile::CheckedTemp file(path);
    pb_ostream_t writeStream{};
    writeStream.callback = &writeCallback;
    writeStream.state = &file;
    writeStream.max_size = encodedSize;
    if (!pb_encode(&writeStream, fields, message) || writeStream.bytes_written != encodedSize || !file.beginVerify())
        return false;

    // Re-encode the same in-memory message and compare each output byte to the
    // closed/reopened temp. An inconsistent second encoding fails closed. This
    // avoids the one-byte XOR collision in upstream SafeFile, without keeping
    // a second encoded copy in RAM. Concurrent mutation remains unsupported.
    pb_ostream_t verifyStream{};
    verifyStream.callback = &compareCallback;
    verifyStream.state = &file;
    verifyStream.max_size = encodedSize;
    if (!pb_encode(&verifyStream, fields, message) || verifyStream.bytes_written != encodedSize)
        return false;
    return file.commit();
}

} // namespace GermesNodeDBSave
