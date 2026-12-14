/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The date a photo was taken, from its EXIF data.
 *
 * gexiv2 is only a dependency of the extensions, and glycin starts a
 * sandboxed loader for each image, too slow for a few hundred photos; the
 * one date needed is easy to reach. EXIF is a TIFF structure, found:
 * - in a JPEG's APP1 segment after "Exif\0\0";
 * - as the whole file in TIFF and the raw formats built on it (DNG, NEF,
 *   CR2, ARW…);
 * - in a PNG's eXIf chunk and a WebP's EXIF chunk;
 * - in a HEIF or AVIF file (phone photos) as the item of type "Exif",
 *   placed by the meta box's iloc.
 * The date is DateTimeOriginal (or DateTimeDigitized) in the Exif IFD, a
 * wall-clock time with no zone: it is read as local time, so names show
 * the time on the camera's clock.
 *
 * Every offset comes from the file and is checked; a file that does not
 * hold together has no date. Nothing here allocates more than a bounded
 * amount, whatever the file says.
 */

#define G_LOG_DOMAIN "peregrine"

#include <config.h>

#include "peregrine-exif.h"

#include <string.h>

#define TAG_EXIF_IFD 0x8769
#define TAG_DATE_TIME_ORIGINAL 0x9003
#define TAG_DATE_TIME_DIGITIZED 0x9004
#define TYPE_ASCII 2
#define TYPE_LONG 4

/* Bounds on what a file can make this read or walk. */
#define MAX_IFD_ENTRIES 1024
#define MAX_SEGMENTS 4096
#define MAX_BOXES 4096
#define MAX_ITEMS 65536

typedef struct
{
    GInputStream *stream;
    GCancellable *cancellable;
} Reader;

/* Reads exactly @length bytes at @offset, or fails. */
static gboolean
read_at (Reader  *reader,
         guint64  offset,
         void    *buffer,
         gsize    length)
{
    gsize got = 0;

    if (length == 0)
    {
        return TRUE;
    }

    if (offset > G_MAXINT64 ||
        !g_seekable_seek (G_SEEKABLE (reader->stream), (goffset) offset, G_SEEK_SET, reader->cancellable, NULL))
    {
        return FALSE;
    }

    return g_input_stream_read_all (reader->stream, buffer, length, &got, reader->cancellable, NULL) &&
           got == length;
}

static guint16
be16 (const guint8 *p)
{
    return (guint16) ((p[0] << 8) | p[1]);
}

static guint32
be32 (const guint8 *p)
{
    return ((guint32) p[0] << 24) | ((guint32) p[1] << 16) | ((guint32) p[2] << 8) | p[3];
}

static guint64
be64 (const guint8 *p)
{
    return ((guint64) be32 (p) << 32) | be32 (p + 4);
}

static guint32
le32 (const guint8 *p)
{
    return ((guint32) p[3] << 24) | ((guint32) p[2] << 16) | ((guint32) p[1] << 8) | p[0];
}

/* A TIFF structure at @start, @size bytes long (G_MAXUINT64: to the end). */
typedef struct
{
    Reader *reader;
    guint64 start;
    guint64 size;
    gboolean big_endian;
} Tiff;

static guint16
tiff16 (Tiff         *tiff,
        const guint8 *p)
{
    return tiff->big_endian ? be16 (p) : (guint16) (p[0] | (p[1] << 8));
}

static guint32
tiff32 (Tiff         *tiff,
        const guint8 *p)
{
    return tiff->big_endian ? be32 (p) : le32 (p);
}

static gboolean
tiff_read (Tiff    *tiff,
           guint32  offset,
           void    *buffer,
           gsize    length)
{
    if ((guint64) offset + length > tiff->size)
    {
        return FALSE;
    }

    return read_at (tiff->reader, tiff->start + offset, buffer, length);
}

/* Looks for @tag in the IFD at @offset; gives its type, count and the
 * four bytes of its value or offset. */
static gboolean
ifd_find (Tiff    *tiff,
          guint32  offset,
          guint16  tag,
          guint16 *type,
          guint32 *count,
          guint8   value[4])
{
    guint8 count_bytes[2];
    guint16 n;
    g_autofree guint8 *entries = NULL;

    if (offset == 0 || !tiff_read (tiff, offset, count_bytes, 2))
    {
        return FALSE;
    }

    n = MIN (tiff16 (tiff, count_bytes), MAX_IFD_ENTRIES);
    entries = g_malloc ((gsize) n * 12);
    if (!tiff_read (tiff, offset + 2, entries, (gsize) n * 12))
    {
        return FALSE;
    }

    for (guint i = 0; i < n; i++)
    {
        const guint8 *entry = entries + i * 12;

        if (tiff16 (tiff, entry) == tag)
        {
            *type = tiff16 (tiff, entry + 2);
            *count = tiff32 (tiff, entry + 4);
            memcpy (value, entry + 8, 4);

            return TRUE;
        }
    }

    return FALSE;
}

static gboolean
two_digits (const char *p,
            int        *value)
{
    if (!g_ascii_isdigit (p[0]) || !g_ascii_isdigit (p[1]))
    {
        return FALSE;
    }

    *value = (p[0] - '0') * 10 + (p[1] - '0');

    return TRUE;
}

/* "YYYY:MM:DD HH:MM:SS" (some writers use "-" or "/" in the date). */
static GDateTime *
parse_exif_date (const char *text)
{
    int century, year, month, day, hour, minute, second;

    if (strlen (text) < 19 ||
        !two_digits (text, &century) || !two_digits (text + 2, &year) ||
        strchr (":-/", text[4]) == NULL || !two_digits (text + 5, &month) ||
        strchr (":-/", text[7]) == NULL || !two_digits (text + 8, &day) ||
        (text[10] != ' ' && text[10] != 'T') ||
        !two_digits (text + 11, &hour) || text[13] != ':' ||
        !two_digits (text + 14, &minute) || text[16] != ':' ||
        !two_digits (text + 17, &second))
    {
        return NULL;
    }

    year += century * 100;
    if (year < 1800 || month < 1 || month > 12 || day < 1 || day > 31 ||
        hour > 23 || minute > 59 || second > 60)
    {
        return NULL;
    }

    return g_date_time_new_local (year, month, day, hour, minute, MIN (second, 59));
}

static GDateTime *
ifd_date (Tiff    *tiff,
          guint32  ifd,
          guint16  tag)
{
    guint16 type;
    guint32 count;
    guint8 value[4];
    char text[33] = { 0 };

    if (!ifd_find (tiff, ifd, tag, &type, &count, value) ||
        type != TYPE_ASCII || count < 19 || count > 32)
    {
        return NULL;
    }

    if (!tiff_read (tiff, tiff32 (tiff, value), text, count))
    {
        return NULL;
    }

    return parse_exif_date (text);
}

static GDateTime *
read_tiff (Reader  *reader,
           guint64  start,
           guint64  size)
{
    Tiff tiff = { reader, start, size, FALSE };
    guint8 header[8];
    guint16 type;
    guint32 count;
    guint8 value[4];
    guint32 exif_ifd;
    GDateTime *date;

    if (!tiff_read (&tiff, 0, header, 8))
    {
        return NULL;
    }

    if (memcmp (header, "MM", 2) == 0)
    {
        tiff.big_endian = TRUE;
    }
    else if (memcmp (header, "II", 2) != 0)
    {
        return NULL;
    }

    if (tiff16 (&tiff, header + 2) != 42)
    {
        return NULL;
    }

    if (!ifd_find (&tiff, tiff32 (&tiff, header + 4), TAG_EXIF_IFD, &type, &count, value) ||
        (type != TYPE_LONG && type != 13 /* IFD */))
    {
        return NULL;
    }

    exif_ifd = tiff32 (&tiff, value);
    date = ifd_date (&tiff, exif_ifd, TAG_DATE_TIME_ORIGINAL);
    if (date == NULL)
    {
        date = ifd_date (&tiff, exif_ifd, TAG_DATE_TIME_DIGITIZED);
    }

    return date;
}

static GDateTime *
read_jpeg (Reader *reader)
{
    guint64 offset = 2;

    for (guint i = 0; i < MAX_SEGMENTS; i++)
    {
        guint8 marker[4];
        guint16 length;

        if (!read_at (reader, offset, marker, 2) || marker[0] != 0xFF)
        {
            return NULL;
        }

        /* Fill bytes before a marker. */
        if (marker[1] == 0xFF)
        {
            offset++;
            continue;
        }

        /* Start of scan or end of image: no more headers. */
        if (marker[1] == 0xDA || marker[1] == 0xD9)
        {
            return NULL;
        }

        /* Markers with no length. */
        if (marker[1] == 0x01 || (marker[1] >= 0xD0 && marker[1] <= 0xD7))
        {
            offset += 2;
            continue;
        }

        if (!read_at (reader, offset + 2, marker + 2, 2))
        {
            return NULL;
        }
        length = be16 (marker + 2);
        if (length < 2)
        {
            return NULL;
        }

        if (marker[1] == 0xE1 && length >= 8 + 8)
        {
            guint8 signature[6];

            if (read_at (reader, offset + 4, signature, 6) && memcmp (signature, "Exif\0\0", 6) == 0)
            {
                GDateTime *date = read_tiff (reader, offset + 10, length - 8);

                if (date != NULL)
                {
                    return date;
                }
            }
        }

        offset += 2 + (guint64) length;
    }

    return NULL;
}

static GDateTime *
read_png (Reader *reader)
{
    guint64 offset = 8;

    for (guint i = 0; i < MAX_SEGMENTS * 16; i++)
    {
        guint8 header[8];
        guint32 length;

        if (!read_at (reader, offset, header, 8))
        {
            return NULL;
        }

        length = be32 (header);
        if (length > G_MAXINT32)
        {
            return NULL;
        }

        if (memcmp (header + 4, "eXIf", 4) == 0)
        {
            return read_tiff (reader, offset + 8, length);
        }
        if (memcmp (header + 4, "IEND", 4) == 0)
        {
            return NULL;
        }

        offset += 12 + (guint64) length;
    }

    return NULL;
}

static GDateTime *
read_webp (Reader *reader)
{
    guint8 header[12];
    guint64 end;
    guint64 offset = 12;

    if (!read_at (reader, 0, header, 12) || memcmp (header + 8, "WEBP", 4) != 0)
    {
        return NULL;
    }
    end = 8 + (guint64) le32 (header + 4);

    for (guint i = 0; i < MAX_SEGMENTS && offset + 8 <= end; i++)
    {
        guint8 chunk[8];
        guint32 size;

        if (!read_at (reader, offset, chunk, 8))
        {
            return NULL;
        }
        size = le32 (chunk + 4);

        if (memcmp (chunk, "EXIF", 4) == 0)
        {
            guint8 signature[6];
            guint64 start = offset + 8;

            /* Some writers keep JPEG's "Exif\0\0" in front. */
            if (size >= 6 && read_at (reader, start, signature, 6) && memcmp (signature, "Exif\0\0", 6) == 0)
            {
                return read_tiff (reader, start + 6, size - 6);
            }

            return read_tiff (reader, start, size);
        }

        offset += 8 + (guint64) size + (size & 1);
    }

    return NULL;
}

/* An ISO BMFF box: its type and where its contents are. */
typedef struct
{
    char type[5];
    guint64 contents;
    guint64 end;
} Box;

static gboolean
read_box (Reader  *reader,
          guint64  offset,
          guint64  limit,
          Box     *box)
{
    guint8 header[16];
    guint64 size;
    guint64 header_size = 8;

    if (offset + 8 > limit || !read_at (reader, offset, header, 8))
    {
        return FALSE;
    }

    size = be32 (header);
    memcpy (box->type, header + 4, 4);
    box->type[4] = '\0';

    if (size == 1)
    {
        if (!read_at (reader, offset + 8, header + 8, 8))
        {
            return FALSE;
        }
        size = be64 (header + 8);
        header_size = 16;
    }
    else if (size == 0)
    {
        size = limit - offset;
    }

    if (size < header_size || size > limit - offset)
    {
        return FALSE;
    }

    box->contents = offset + header_size;
    box->end = offset + size;

    return TRUE;
}

/* Finds the box of @type among those from @offset to @limit. */
static gboolean
find_box (Reader     *reader,
          guint64     offset,
          guint64     limit,
          const char *type,
          Box        *box)
{
    for (guint i = 0; i < MAX_BOXES && offset < limit; i++)
    {
        if (!read_box (reader, offset, limit, box))
        {
            return FALSE;
        }
        if (strcmp (box->type, type) == 0)
        {
            return TRUE;
        }
        offset = box->end;
    }

    return FALSE;
}

static gboolean
read_uint (Reader  *reader,
           guint64 *offset,
           guint64  limit,
           guint    size,
           guint64 *value)
{
    guint8 bytes[8];

    *value = 0;
    if (size == 0)
    {
        return TRUE;
    }
    if (size > 8 || *offset + size > limit || !read_at (reader, *offset, bytes, size))
    {
        return FALSE;
    }

    for (guint i = 0; i < size; i++)
    {
        *value = (*value << 8) | bytes[i];
    }
    *offset += size;

    return TRUE;
}

/* The id of the item of type "Exif" in an iinf box. */
static gboolean
find_exif_item (Reader  *reader,
                Box     *iinf,
                guint32 *item_id)
{
    guint64 offset = iinf->contents;
    guint64 version;
    guint64 count;

    if (!read_uint (reader, &offset, iinf->end, 1, &version))
    {
        return FALSE;
    }
    offset += 3;
    if (!read_uint (reader, &offset, iinf->end, version == 0 ? 2 : 4, &count))
    {
        return FALSE;
    }

    for (guint64 i = 0; i < MIN (count, MAX_ITEMS); i++)
    {
        Box infe;
        guint64 entry;
        guint64 entry_version;
        guint64 id;
        guint8 type[4];

        if (!read_box (reader, offset, iinf->end, &infe))
        {
            return FALSE;
        }
        offset = infe.end;
        if (strcmp (infe.type, "infe") != 0)
        {
            continue;
        }

        entry = infe.contents;
        if (!read_uint (reader, &entry, infe.end, 1, &entry_version) || entry_version < 2)
        {
            continue;
        }
        entry += 3;
        if (!read_uint (reader, &entry, infe.end, entry_version == 2 ? 2 : 4, &id))
        {
            continue;
        }
        entry += 2; /* item_protection_index */
        if (entry + 4 > infe.end || !read_at (reader, entry, type, 4))
        {
            continue;
        }

        if (memcmp (type, "Exif", 4) == 0)
        {
            *item_id = (guint32) id;

            return TRUE;
        }
    }

    return FALSE;
}

/* Where item @item_id's data starts, from an iloc box (first extent,
 * stored in the file itself). */
static gboolean
find_item_offset (Reader  *reader,
                  Box     *iloc,
                  guint32  item_id,
                  guint64 *start,
                  guint64 *length)
{
    guint64 offset = iloc->contents;
    guint64 version, sizes, more_sizes, count;
    guint offset_size, length_size, base_offset_size, index_size = 0;

    if (!read_uint (reader, &offset, iloc->end, 1, &version) || version > 2)
    {
        return FALSE;
    }
    offset += 3;
    if (!read_uint (reader, &offset, iloc->end, 1, &sizes) ||
        !read_uint (reader, &offset, iloc->end, 1, &more_sizes))
    {
        return FALSE;
    }
    offset_size = sizes >> 4;
    length_size = sizes & 0xF;
    base_offset_size = more_sizes >> 4;
    if (version == 1 || version == 2)
    {
        index_size = more_sizes & 0xF;
    }
    if (!read_uint (reader, &offset, iloc->end, version < 2 ? 2 : 4, &count))
    {
        return FALSE;
    }

    for (guint64 i = 0; i < MIN (count, MAX_ITEMS); i++)
    {
        guint64 id, method = 0, reference, base, extents;

        if (!read_uint (reader, &offset, iloc->end, version < 2 ? 2 : 4, &id))
        {
            return FALSE;
        }
        if ((version == 1 || version == 2) && !read_uint (reader, &offset, iloc->end, 2, &method))
        {
            return FALSE;
        }
        if (!read_uint (reader, &offset, iloc->end, 2, &reference) ||
            !read_uint (reader, &offset, iloc->end, base_offset_size, &base) ||
            !read_uint (reader, &offset, iloc->end, 2, &extents))
        {
            return FALSE;
        }

        for (guint64 j = 0; j < extents; j++)
        {
            guint64 index, extent_offset, extent_length;

            if (!read_uint (reader, &offset, iloc->end, index_size, &index) ||
                !read_uint (reader, &offset, iloc->end, offset_size, &extent_offset) ||
                !read_uint (reader, &offset, iloc->end, length_size, &extent_length))
            {
                return FALSE;
            }

            if (id == item_id && j == 0)
            {
                if ((method & 0xF) != 0 || reference != 0 || base > G_MAXUINT64 - extent_offset)
                {
                    return FALSE;
                }
                *start = base + extent_offset;
                *length = extent_length != 0 ? extent_length : G_MAXUINT64;

                return TRUE;
            }
        }
    }

    return FALSE;
}

static GDateTime *
read_heif (Reader *reader)
{
    Box meta, iinf, iloc;
    guint64 start, length;
    guint32 item_id;
    guint8 header_offset[4];
    guint64 skip;

    if (!find_box (reader, 0, G_MAXINT64, "meta", &meta))
    {
        return NULL;
    }
    /* meta is a full box: version and flags first. */
    meta.contents += 4;

    if (!find_box (reader, meta.contents, meta.end, "iinf", &iinf) ||
        !find_exif_item (reader, &iinf, &item_id) ||
        !find_box (reader, meta.contents, meta.end, "iloc", &iloc) ||
        !find_item_offset (reader, &iloc, item_id, &start, &length))
    {
        return NULL;
    }

    /* The item starts with the offset of the TIFF header after it. */
    if (length < 4 || !read_at (reader, start, header_offset, 4))
    {
        return NULL;
    }
    skip = 4 + (guint64) be32 (header_offset);
    if (skip >= length)
    {
        return NULL;
    }

    return read_tiff (reader, start + skip, length == G_MAXUINT64 ? G_MAXUINT64 : length - skip);
}

/**
 * peregrine_exif_read_date_taken:
 * @stream: a seekable stream over the whole file
 * @cancellable: (nullable): to stop reading
 *
 * Returns: (transfer full) (nullable): when the photo was taken, as local
 *   time, or %NULL when the file says nothing usable.
 */
GDateTime *
peregrine_exif_read_date_taken (GInputStream *stream,
                                GCancellable *cancellable)
{
    Reader reader = { stream, cancellable };
    guint8 magic[12];

    g_return_val_if_fail (G_IS_SEEKABLE (stream), NULL);

    if (!read_at (&reader, 0, magic, 12))
    {
        return NULL;
    }

    if (magic[0] == 0xFF && magic[1] == 0xD8)
    {
        return read_jpeg (&reader);
    }
    if (memcmp (magic, "II*\0", 4) == 0 || memcmp (magic, "MM\0*", 4) == 0)
    {
        return read_tiff (&reader, 0, G_MAXUINT64);
    }
    if (memcmp (magic, "\x89PNG\r\n\x1a\n", 8) == 0)
    {
        return read_png (&reader);
    }
    if (memcmp (magic, "RIFF", 4) == 0)
    {
        return read_webp (&reader);
    }
    if (memcmp (magic + 4, "ftyp", 4) == 0)
    {
        return read_heif (&reader);
    }

    return NULL;
}

/**
 * peregrine_exif_get_date_taken:
 * @file: a file, read from this thread
 * @cancellable: (nullable): to stop reading
 *
 * Returns: (transfer full) (nullable): see
 *   peregrine_exif_read_date_taken().
 */
GDateTime *
peregrine_exif_get_date_taken (GFile        *file,
                               GCancellable *cancellable)
{
    g_autoptr (GFileInputStream) stream = g_file_read (file, cancellable, NULL);
    g_autoptr (GBufferedInputStream) buffered = NULL;

    if (stream == NULL)
    {
        return NULL;
    }

    /* Many small reads near each other: buffer them. */
    buffered = G_BUFFERED_INPUT_STREAM (g_buffered_input_stream_new_sized (G_INPUT_STREAM (stream), 16 * 1024));

    return peregrine_exif_read_date_taken (G_INPUT_STREAM (buffered), cancellable);
}
