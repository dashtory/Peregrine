/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The date a photo was taken, from its EXIF data: in a JPEG, a TIFF (and
 * raw formats built on it), a PNG, a WebP and a HEIF. The files are built
 * here byte by byte. Cut short or scrambled, a file gives no date, or some
 * date, and never a crash.
 */

#include <config.h>

#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string.h>

#include "peregrine/peregrine-exif.h"

#define TAG_ORIGINAL 0x9003
#define TAG_DIGITIZED 0x9004

static void
put16 (GByteArray *array,
       gboolean    big,
       guint16     value)
{
    guint8 bytes[2] = { big ? value >> 8 : value & 0xFF, big ? value & 0xFF : value >> 8 };

    g_byte_array_append (array, bytes, 2);
}

static void
put32 (GByteArray *array,
       gboolean    big,
       guint32     value)
{
    guint8 bytes[4];

    for (int i = 0; i < 4; i++)
    {
        bytes[big ? 3 - i : i] = (value >> (8 * i)) & 0xFF;
    }
    g_byte_array_append (array, bytes, 4);
}

static void
put_text (GByteArray *array,
          const char *text,
          gsize       length)
{
    g_byte_array_append (array, (const guint8 *) text, length);
}

/* A TIFF with IFD0 pointing to an Exif IFD holding @tag = @date. */
static GByteArray *
make_tiff (gboolean    big,
           guint16     tag,
           const char *date)
{
    GByteArray *tiff = g_byte_array_new ();

    put_text (tiff, big ? "MM" : "II", 2);
    put16 (tiff, big, 42);
    put32 (tiff, big, 8);
    /* IFD0 at 8: one entry, the Exif IFD at 26. */
    put16 (tiff, big, 1);
    put16 (tiff, big, 0x8769);
    put16 (tiff, big, 4);
    put32 (tiff, big, 1);
    put32 (tiff, big, 26);
    put32 (tiff, big, 0);
    /* Exif IFD at 26: the date's text at 44. */
    put16 (tiff, big, 1);
    put16 (tiff, big, tag);
    put16 (tiff, big, 2);
    put32 (tiff, big, 20);
    put32 (tiff, big, 44);
    put32 (tiff, big, 0);
    put_text (tiff, date, 20);
    g_assert_cmpuint (tiff->len, ==, 64);

    return tiff;
}

static GBytes *
make_jpeg (GByteArray *tiff)
{
    GByteArray *jpeg = g_byte_array_new ();
    guint8 soi[] = { 0xFF, 0xD8 };
    guint8 app0[] = { 0xFF, 0xE0, 0x00, 0x10, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0 };
    guint8 app1[] = { 0xFF, 0xE1 };
    guint8 sos[] = { 0xFF, 0xDA, 0x00, 0x02, 0x12, 0x34, 0xFF, 0xD9 };

    g_byte_array_append (jpeg, soi, sizeof (soi));
    g_byte_array_append (jpeg, app0, sizeof (app0));
    g_byte_array_append (jpeg, app1, sizeof (app1));
    put16 (jpeg, TRUE, 2 + 6 + tiff->len);
    put_text (jpeg, "Exif\0\0", 6);
    g_byte_array_append (jpeg, tiff->data, tiff->len);
    g_byte_array_append (jpeg, sos, sizeof (sos));

    return g_byte_array_free_to_bytes (jpeg);
}

static void
put_png_chunk (GByteArray   *png,
               const char   *type,
               const guint8 *data,
               guint32       length)
{
    put32 (png, TRUE, length);
    put_text (png, type, 4);
    if (length > 0)
    {
        g_byte_array_append (png, data, length);
    }
    put32 (png, TRUE, 0); /* CRC, not checked */
}

static GBytes *
make_png (GByteArray *tiff)
{
    GByteArray *png = g_byte_array_new ();
    guint8 ihdr[13] = { 0, 0, 0, 1, 0, 0, 0, 1, 8, 2, 0, 0, 0 };
    guint8 idat[4] = { 1, 2, 3, 4 };

    put_text (png, "\x89PNG\r\n\x1a\n", 8);
    put_png_chunk (png, "IHDR", ihdr, sizeof (ihdr));
    put_png_chunk (png, "IDAT", idat, sizeof (idat));
    put_png_chunk (png, "eXIf", tiff->data, tiff->len);
    put_png_chunk (png, "IEND", NULL, 0);

    return g_byte_array_free_to_bytes (png);
}

static GBytes *
make_webp (GByteArray *tiff,
           gboolean    exif_prefix)
{
    GByteArray *webp = g_byte_array_new ();
    guint8 vp8x[10] = { 0x08 };
    guint32 exif_size = tiff->len + (exif_prefix ? 6 : 0);

    put_text (webp, "RIFF", 4);
    put32 (webp, FALSE, 4 + (8 + 10) + (8 + exif_size + (exif_size & 1)));
    put_text (webp, "WEBP", 4);
    put_text (webp, "VP8X", 4);
    put32 (webp, FALSE, 10);
    g_byte_array_append (webp, vp8x, 10);
    put_text (webp, "EXIF", 4);
    put32 (webp, FALSE, exif_size);
    if (exif_prefix)
    {
        put_text (webp, "Exif\0\0", 6);
    }
    g_byte_array_append (webp, tiff->data, tiff->len);
    if (exif_size & 1)
    {
        put_text (webp, "\0", 1);
    }

    return g_byte_array_free_to_bytes (webp);
}

static void
put_box_header (GByteArray *array,
                guint32     size,
                const char *type)
{
    put32 (array, TRUE, size);
    put_text (array, type, 4);
}

/* ftyp, meta (hdlr, iinf with a picture and the Exif item, iloc), mdat
 * with the Exif item: 4 bytes of offset, "Exif\0\0", the TIFF. */
static GBytes *
make_heif (GByteArray *tiff,
           guint       iloc_version)
{
    GByteArray *heif = g_byte_array_new ();
    g_autoptr (GByteArray) infe_picture = g_byte_array_new ();
    g_autoptr (GByteArray) infe_exif = g_byte_array_new ();
    g_autoptr (GByteArray) iinf = g_byte_array_new ();
    g_autoptr (GByteArray) iloc = g_byte_array_new ();
    g_autoptr (GByteArray) meta = g_byte_array_new ();
    guint32 item_length = 4 + 6 + tiff->len;
    guint32 item_offset;
    guint32 iloc_size;

    put_box_header (heif, 24, "ftyp");
    put_text (heif, "heic", 4);
    put32 (heif, TRUE, 0);
    put_text (heif, "mif1heic", 8);

    /* infe v2: id, protection index, type, empty name. */
    put_box_header (infe_picture, 21, "infe");
    put32 (infe_picture, TRUE, 2 << 24);
    put16 (infe_picture, TRUE, 1);
    put16 (infe_picture, TRUE, 0);
    put_text (infe_picture, "hvc1", 4);
    put_text (infe_picture, "", 1);
    put_box_header (infe_exif, 21, "infe");
    put32 (infe_exif, TRUE, 2 << 24);
    put16 (infe_exif, TRUE, 7);
    put16 (infe_exif, TRUE, 0);
    put_text (infe_exif, "Exif", 4);
    put_text (infe_exif, "", 1);

    put_box_header (iinf, 8 + 4 + 2 + infe_picture->len + infe_exif->len, "iinf");
    put32 (iinf, TRUE, 0);
    put16 (iinf, TRUE, 2);
    g_byte_array_append (iinf, infe_picture->data, infe_picture->len);
    g_byte_array_append (iinf, infe_exif->data, infe_exif->len);

    /* iloc: offsets and lengths of 4 bytes, no base offset; two items with
     * one extent each (v1 adds a construction method of 0). */
    iloc_size = 8 + 4 + 2 + 2 + 2 * (2 + (iloc_version == 1 ? 2 : 0) + 2 + 2 + 8);
    item_offset = heif->len + 8 /* meta */ + 4 + 32 /* hdlr */ + iinf->len + iloc_size + 8 /* mdat */;
    put_box_header (iloc, iloc_size, "iloc");
    put32 (iloc, TRUE, iloc_version << 24);
    g_byte_array_append (iloc, (const guint8 *) "\x44\x00", 2);
    put16 (iloc, TRUE, 2);
    for (guint16 id = 1; id <= 7; id += 6)
    {
        put16 (iloc, TRUE, id);
        if (iloc_version == 1)
        {
            put16 (iloc, TRUE, 0);
        }
        put16 (iloc, TRUE, 0);
        put16 (iloc, TRUE, 1);
        put32 (iloc, TRUE, id == 7 ? item_offset : 0);
        put32 (iloc, TRUE, id == 7 ? item_length : 0);
    }
    g_assert_cmpuint (iloc->len, ==, iloc_size);

    put_box_header (meta, 8 + 4 + 32 + iinf->len + iloc->len, "meta");
    put32 (meta, TRUE, 0);
    put_box_header (meta, 32, "hdlr");
    put_text (meta, "\0\0\0\0\0\0\0\0pict\0\0\0\0\0\0\0\0\0\0\0\0", 24);
    g_byte_array_append (meta, iinf->data, iinf->len);
    g_byte_array_append (meta, iloc->data, iloc->len);
    g_byte_array_append (heif, meta->data, meta->len);

    put_box_header (heif, 8 + item_length, "mdat");
    g_assert_cmpuint (heif->len, ==, item_offset);
    put32 (heif, TRUE, 6);
    put_text (heif, "Exif\0\0", 6);
    g_byte_array_append (heif, tiff->data, tiff->len);

    return g_byte_array_free_to_bytes (heif);
}

static GDateTime *
read_bytes (GBytes *bytes)
{
    g_autoptr (GInputStream) stream = g_memory_input_stream_new_from_bytes (bytes);

    return peregrine_exif_read_date_taken (stream, NULL);
}

static void
assert_date (GBytes *bytes,
             int     year,
             int     month,
             int     day,
             int     hour,
             int     minute,
             int     second)
{
    g_autoptr (GDateTime) date = read_bytes (bytes);
    g_autoptr (GDateTime) expected = g_date_time_new_local (year, month, day, hour, minute, second);

    g_assert_nonnull (date);
    g_assert_true (g_date_time_equal (date, expected));
}

/* Cut short at every length, and with bytes scrambled: no crash. */
static void
assert_sturdy (GBytes *bytes)
{
    gsize size;
    const guint8 *data = g_bytes_get_data (bytes, &size);
    g_autoptr (GRand) rand = g_rand_new_with_seed (20261213);

    for (gsize length = 0; length < size; length++)
    {
        g_autoptr (GBytes) cut = g_bytes_new (data, length);
        g_autoptr (GDateTime) date = read_bytes (cut);
    }

    for (guint round = 0; round < 3000; round++)
    {
        g_autofree guint8 *copy = g_memdup2 (data, size);
        g_autoptr (GBytes) scrambled = NULL;
        g_autoptr (GDateTime) date = NULL;

        for (guint flips = g_rand_int_range (rand, 1, 4); flips > 0; flips--)
        {
            copy[g_rand_int_range (rand, 0, size)] = g_rand_int_range (rand, 0, 256);
        }
        scrambled = g_bytes_new_take (g_steal_pointer (&copy), size);
        date = read_bytes (scrambled);
    }
}

static void
test_tiff (void)
{
    g_autoptr (GByteArray) little = make_tiff (FALSE, TAG_ORIGINAL, "2026:08:14 18:22:05");
    g_autoptr (GByteArray) big = make_tiff (TRUE, TAG_ORIGINAL, "2025:01:31 00:00:59");
    g_autoptr (GBytes) little_bytes = g_bytes_new (little->data, little->len);
    g_autoptr (GBytes) big_bytes = g_bytes_new (big->data, big->len);

    assert_date (little_bytes, 2026, 8, 14, 18, 22, 5);
    assert_date (big_bytes, 2025, 1, 31, 0, 0, 59);
    assert_sturdy (little_bytes);
    assert_sturdy (big_bytes);
}

static void
test_jpeg (void)
{
    g_autoptr (GByteArray) tiff = make_tiff (FALSE, TAG_ORIGINAL, "2026:08:14 18:22:05");
    g_autoptr (GBytes) jpeg = make_jpeg (tiff);

    assert_date (jpeg, 2026, 8, 14, 18, 22, 5);
    assert_sturdy (jpeg);
}

static void
test_digitized (void)
{
    g_autoptr (GByteArray) tiff = make_tiff (TRUE, TAG_DIGITIZED, "2024:02:29 12:30:00");
    g_autoptr (GBytes) jpeg = make_jpeg (tiff);

    assert_date (jpeg, 2024, 2, 29, 12, 30, 0);
}

static void
test_png (void)
{
    g_autoptr (GByteArray) tiff = make_tiff (TRUE, TAG_ORIGINAL, "2026:08:14 18:22:05");
    g_autoptr (GBytes) png = make_png (tiff);

    assert_date (png, 2026, 8, 14, 18, 22, 5);
    assert_sturdy (png);
}

static void
test_webp (void)
{
    g_autoptr (GByteArray) tiff = make_tiff (FALSE, TAG_ORIGINAL, "2026:08:14 18:22:05");
    g_autoptr (GBytes) plain = make_webp (tiff, FALSE);
    g_autoptr (GBytes) prefixed = make_webp (tiff, TRUE);

    assert_date (plain, 2026, 8, 14, 18, 22, 5);
    assert_date (prefixed, 2026, 8, 14, 18, 22, 5);
    assert_sturdy (prefixed);
}

static void
test_heif (void)
{
    g_autoptr (GByteArray) tiff = make_tiff (TRUE, TAG_ORIGINAL, "2026:08:14 18:22:05");
    g_autoptr (GBytes) version_0 = make_heif (tiff, 0);
    g_autoptr (GBytes) version_1 = make_heif (tiff, 1);

    assert_date (version_0, 2026, 8, 14, 18, 22, 5);
    assert_date (version_1, 2026, 8, 14, 18, 22, 5);
    assert_sturdy (version_0);
    assert_sturdy (version_1);
}

static void
test_no_date (void)
{
    const char *bad_dates[] =
    {
        "0000:00:00 00:00:00", "    :  :     :  :  ", "2026:13:01 00:00:00", "2026:12:32 00:00:00",
        "2026:12:01 24:00:00", "2026:12:01T00:00:0x",
    };
    g_autoptr (GBytes) text = g_bytes_new_static ("just some text, not an image", 28);
    g_autoptr (GBytes) empty = g_bytes_new_static ("", 0);
    g_autoptr (GDateTime) from_text = read_bytes (text);
    g_autoptr (GDateTime) from_empty = read_bytes (empty);

    g_assert_null (from_text);
    g_assert_null (from_empty);

    for (guint i = 0; i < G_N_ELEMENTS (bad_dates); i++)
    {
        g_autoptr (GByteArray) tiff = make_tiff (FALSE, TAG_ORIGINAL, bad_dates[i]);
        g_autoptr (GBytes) jpeg = make_jpeg (tiff);
        g_autoptr (GDateTime) date = read_bytes (jpeg);

        g_assert_null (date);
    }

    /* Another tag only. */
    {
        g_autoptr (GByteArray) tiff = make_tiff (FALSE, 0x9010, "2026:08:14 18:22:05");
        g_autoptr (GBytes) jpeg = make_jpeg (tiff);
        g_autoptr (GDateTime) date = read_bytes (jpeg);

        g_assert_null (date);
    }
}

/* An IFD claiming 65535 entries far past the end, a loop of boxes and
 * segments: bounded. */
static void
test_hostile_counts (void)
{
    g_autoptr (GByteArray) tiff = make_tiff (FALSE, TAG_ORIGINAL, "2026:08:14 18:22:05");
    g_autoptr (GBytes) bytes = NULL;
    g_autoptr (GDateTime) date = NULL;
    guint8 zero_length_box[16] = { 0, 0, 0, 8, 'f', 't', 'y', 'p', 0, 0, 0, 8, 'f', 'r', 'e', 'e' };
    g_autoptr (GBytes) boxes = g_bytes_new (zero_length_box, sizeof (zero_length_box));
    g_autoptr (GDateTime) from_boxes = read_bytes (boxes);

    tiff->data[8] = 0xFF;
    tiff->data[9] = 0xFF;
    bytes = g_bytes_new (tiff->data, tiff->len);
    date = read_bytes (bytes);

    g_assert_null (date);
    g_assert_null (from_boxes);
}

static void
test_file (void)
{
    g_autoptr (GByteArray) tiff = make_tiff (FALSE, TAG_ORIGINAL, "2026:08:14 18:22:05");
    g_autoptr (GBytes) jpeg = make_jpeg (tiff);
    g_autofree char *dir = g_dir_make_tmp ("exif-XXXXXX", NULL);
    g_autofree char *path = g_build_filename (dir, "photo.jpg", NULL);
    g_autoptr (GFile) file = g_file_new_for_path (path);
    g_autoptr (GFile) missing = g_file_new_build_filename (dir, "missing.jpg", NULL);
    g_autoptr (GDateTime) date = NULL;
    g_autoptr (GDateTime) none = NULL;
    g_autoptr (GDateTime) expected = g_date_time_new_local (2026, 8, 14, 18, 22, 5);

    g_assert_true (g_file_set_contents (path, g_bytes_get_data (jpeg, NULL), g_bytes_get_size (jpeg), NULL));
    date = peregrine_exif_get_date_taken (file, NULL);
    none = peregrine_exif_get_date_taken (missing, NULL);

    g_assert_nonnull (date);
    g_assert_true (g_date_time_equal (date, expected));
    g_assert_null (none);

    g_unlink (path);
    g_rmdir (dir);
}

int
main (int   argc,
      char *argv[])
{
    g_test_init (&argc, &argv, NULL);

    g_test_add_func ("/peregrine/exif/tiff", test_tiff);
    g_test_add_func ("/peregrine/exif/jpeg", test_jpeg);
    g_test_add_func ("/peregrine/exif/digitized", test_digitized);
    g_test_add_func ("/peregrine/exif/png", test_png);
    g_test_add_func ("/peregrine/exif/webp", test_webp);
    g_test_add_func ("/peregrine/exif/heif", test_heif);
    g_test_add_func ("/peregrine/exif/no-date", test_no_date);
    g_test_add_func ("/peregrine/exif/hostile-counts", test_hostile_counts);
    g_test_add_func ("/peregrine/exif/file", test_file);

    return g_test_run ();
}
