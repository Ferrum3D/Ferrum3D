#pragma once
#include <Core/Serialization/BinarySerialization.h>
#include <Core/Serialization/JsonSerialization.h>

namespace FE::Serialization
{
    //! @brief Find out the format of a document without changing the position in the stream.
    //!
    //! @param stream               The stream positioned at the beginning of the document.
    //! @param expectedPackedHeader The header a packed binary document of the expected type begins with.
    Format DetectDocumentFormat(IO::IStream& stream, uint64_t expectedPackedHeader);


    //! @brief Read a document in any supported format.
    //!
    //! @param stream The stream positioned at the beginning of the document.
    //! @param value  The object to read into.
    template<class T>
    ResultCode LoadDocument(IO::IStream& stream, T& value)
    {
        switch (DetectDocumentFormat(stream, HashAll(Rtti::GetTypeID<T>(), GetVersion<T>(), GetSchemaHash<T>())))
        {
        case Format::kTaggedBinary:
            {
                TaggedBinaryFormat format;
                DeserializationContext context(&stream, format);
                return context.Load(value);
            }
        case Format::kPackedBinary:
            {
                PackedBinaryFormat format;
                DeserializationContext context(&stream, format);
                return context.Load(value);
            }
        default:
            {
                JsonFormat format;
                DeserializationContext context(&stream, format);
                return context.Load(value);
            }
        }
    }
} // namespace FE::Serialization
