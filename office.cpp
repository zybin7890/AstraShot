// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "recognition.h"

#include <array>
#include <QDataStream>
#include <QSaveFile>
#include <QXmlStreamWriter>

namespace recognition
{
namespace
{
struct Part
{
    QByteArray name, body;
    quint32    offset = 0, crc = 0;
};
quint32 checksum ( QByteArrayView input )
{
    static constexpr auto table = []
    {
        std::array<quint32, 256> result{};
        for ( quint32 i = 0; i < 256; ++i )
        {
            quint32 value = i;
            for ( int j = 0; j < 8; ++j )
                value = ( value >> 1 ) ^ ( ( value & 1 ) ? 0xedb88320U : 0 );
            result[ i ] = value;
        }
        return result;
    }();
    quint32 result = ~quint32 ( 0 );
    for ( unsigned char c : input )
        result = table[ ( result ^ c ) & 255 ] ^ ( result >> 8 );
    return ~result;
}

// OPC packages here contain a small fixed set of UTF-8 XML parts. Stored ZIP
// entries keep this export path independent of any office suite or shell tool.
bool store ( const QString& path, QList<Part> parts, QString& error )
{
    QSaveFile output ( path );
    if ( !output.open ( QIODevice::WriteOnly ) )
    {
        error = output.errorString ();
        return false;
    }
    QDataStream stream ( &output );
    stream.setByteOrder ( QDataStream::LittleEndian );
    auto put = [ & ] ( const QByteArray& data )
    {
        stream.writeRawData ( data.constData (), int ( data.size () ) );
    };
    auto fields = [ & ] ( const Part& file )
    {
        stream << quint16 ( 20 ) << quint16 ( 0x800 ) << quint16 ( 0 ) << quint16 ( 0 ) << quint16 ( 33 ) << file.crc
               << quint32 ( file.body.size () ) << quint32 ( file.body.size () ) << quint16 ( file.name.size () )
               << quint16 ( 0 );
    };
    for ( auto& file : parts )
    {
        if ( file.body.isEmpty () || file.body.size () > 128 * 1024 * 1024 )
        {
            error = "文档内容过大或包含无法导出的字符，请分段导出。";
            return false;
        }
        file.offset = quint32 ( output.pos () );
        file.crc    = checksum ( file.body );
        stream << quint32 ( 0x04034b50 );
        fields ( file );
        put ( file.name );
        put ( file.body );
    }
    const auto start = quint32 ( output.pos () );
    for ( const auto& file : std::as_const ( parts ) )
    {
        stream << quint32 ( 0x02014b50 ) << quint16 ( 20 );
        fields ( file );
        stream << quint16 ( 0 ) << quint16 ( 0 ) << quint16 ( 0 ) << quint32 ( 0 ) << file.offset;
        put ( file.name );
    }
    const auto length = quint32 ( output.pos () ) - start;
    stream << quint32 ( 0x06054b50 ) << quint16 ( 0 ) << quint16 ( 0 ) << quint16 ( parts.size () )
           << quint16 ( parts.size () ) << length << start << quint16 ( 0 );
    if ( stream.status () != QDataStream::Ok || !output.commit () )
    {
        error = output.errorString ();
        return false;
    }
    return true;
}

QByteArray relationships ( QByteArray type, QByteArray target )
{
    return R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships"><Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/)"
         + type + "\" Target=\"" + target + "\"/></Relationships>";
}
QByteArray types ( bool spreadsheet )
{
    QByteArray files = R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">
<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>
<Default Extension="xml" ContentType="application/xml"/>)";
    if ( spreadsheet )
        files += R"(
<Override PartName="/xl/workbook.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml"/>
<Override PartName="/xl/worksheets/sheet1.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml"/>)";
    else
        files += R"(
<Override PartName="/word/document.xml" ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml"/>)";
    return files + "</Types>";
}
QString column ( int x )
{
    QString name;
    for ( ++x; x > 0; x = ( x - 1 ) / 26 )
        name.prepend ( QChar ( u'A' + ( x - 1 ) % 26 ) );
    return name;
}
void xmlText ( QXmlStreamWriter& writer, const QString& tag, const QString& text )
{
    writer.writeStartElement ( tag );
    writer.writeAttribute ( "xml:space", "preserve" );
    writer.writeCharacters ( text );
    writer.writeEndElement ();
}
} // namespace

bool saveWord ( const QString& path, const QString& text, QString& error )
{
    if ( text.trimmed ().isEmpty () )
    {
        error = "没有可导出的文字。";
        return false;
    }
    QByteArray       document;
    QXmlStreamWriter xml ( &document );
    xml.writeStartDocument ();
    xml.writeStartElement ( "w:document" );
    xml.writeNamespace ( "http://schemas.openxmlformats.org/wordprocessingml/2006/main", "w" );
    xml.writeStartElement ( "w:body" );
    for ( const auto line : QStringView ( text ).split ( u'\n' ) )
    {
        xml.writeStartElement ( "w:p" );
        xml.writeStartElement ( "w:r" );
        bool first = true;
        for ( const auto field : line.split ( u'\t' ) )
        {
            if ( !first )
                xml.writeEmptyElement ( "w:tab" );
            xmlText ( xml, "w:t", field.toString () );
            first = false;
        }
        xml.writeEndElement ();
        xml.writeEndElement ();
    }
    xml.writeEndDocument ();
    if ( xml.hasError () )
    {
        error = "请移除不能写入文档的控制字符。";
        return false;
    }
    return store (
        path,
        { { "[Content_Types].xml", types ( false ) },
            { "_rels/.rels", relationships ( "officeDocument", "word/document.xml" ) },
            { "word/document.xml", document } },
        error
    );
}
bool saveExcel ( const QString& path, const Sheet& sheet, QString& error )
{
    if ( sheet.isEmpty () || sheet.first ().isEmpty () )
    {
        error = "没有可导出的单元格。";
        return false;
    }
    const int  width = int ( sheet.first ().size () );
    QList<int> widths ( width, 12 );
    for ( const auto& row : sheet )
    {
        if ( row.size () != width )
        {
            error = "单元格数量不一致。";
            return false;
        }
        for ( int c = 0; c < width; ++c )
        {
            if ( row[ c ].size () > 32767 )
            {
                error = "单元格文字超过 32767 个字符，请拆分后再导出。";
                return false;
            }
            int units = 0;
            for ( QChar ch : row[ c ] )
                units += ch.unicode () > 255 ? 2 : 1;
            widths[ c ] = qBound ( widths[ c ], units + 3, 54 );
        }
    }
    const QByteArray workbook = R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<workbook xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"
 xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships">
<sheets><sheet name="识别结果" sheetId="1" r:id="rId1"/></sheets></workbook>)";
    QByteArray       page;
    QXmlStreamWriter xml ( &page );
    xml.writeStartDocument ();
    xml.writeStartElement ( "worksheet" );
    xml.writeDefaultNamespace ( "http://schemas.openxmlformats.org/spreadsheetml/2006/main" );
    xml.writeStartElement ( "cols" );
    for ( int i = 0; i < width; ++i )
    {
        xml.writeEmptyElement ( "col" );
        xml.writeAttribute ( "min", QString::number ( i + 1 ) );
        xml.writeAttribute ( "max", QString::number ( i + 1 ) );
        xml.writeAttribute ( "width", QString::number ( widths[ i ] ) );
        xml.writeAttribute ( "customWidth", "1" );
    }
    xml.writeEndElement ();
    xml.writeStartElement ( "sheetData" );
    for ( int r = 0; r < sheet.size (); ++r )
    {
        xml.writeStartElement ( "row" );
        xml.writeAttribute ( "r", QString::number ( r + 1 ) );
        for ( int c = 0; c < width; ++c )
        {
            // An OCR result may be a formula-like label or an identifier with
            // leading zeroes. It is always user-visible text, never a formula.
            xml.writeStartElement ( "c" );
            xml.writeAttribute ( "r", column ( c ) + QString::number ( r + 1 ) );
            xml.writeAttribute ( "t", "inlineStr" );
            xml.writeStartElement ( "is" );
            xmlText ( xml, "t", sheet[ r ][ c ] );
            xml.writeEndElement ();
            xml.writeEndElement ();
        }
        xml.writeEndElement ();
    }
    xml.writeEndDocument ();
    if ( xml.hasError () )
    {
        error = "请移除不能写入表格的控制字符。";
        return false;
    }
    return store (
        path,
        { { "[Content_Types].xml", types ( true ) },
            { "_rels/.rels", relationships ( "officeDocument", "xl/workbook.xml" ) },
            { "xl/workbook.xml", workbook },
            { "xl/_rels/workbook.xml.rels", relationships ( "worksheet", "worksheets/sheet1.xml" ) },
            { "xl/worksheets/sheet1.xml", page } },
        error
    );
}
} // namespace recognition
