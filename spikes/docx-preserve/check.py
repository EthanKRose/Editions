# THROWAWAY SPIKE. Builds a fixture full of content the model does not know, edits it, proves the rest survived.
import sys, zipfile, subprocess, xml.etree.ElementTree as ET, os, struct, zlib
exe, d = sys.argv[1], sys.argv[2]; os.makedirs(d, exist_ok=True); src, dst = f'{d}/in.docx', f'{d}/out.docx'
W='http://schemas.openxmlformats.org/wordprocessingml/2006/main'
def png():
    c=lambda t,b: struct.pack('>I',len(b))+t+b+struct.pack('>I',zlib.crc32(t+b)); return b'\x89PNG\r\n\x1a\n'+c(b'IHDR',struct.pack('>IIBBBBB',2,2,8,2,0,0,0))+c(b'IDAT',zlib.compress(b'\0\xff\0\0\0\xff\0'*2))+c(b'IEND',b'')
doc=f'''<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<w:document xmlns:w="{W}" xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships" xmlns:m="http://schemas.openxmlformats.org/officeDocument/2006/math" xmlns:mc="http://schemas.openxmlformats.org/markup-compatibility/2006" xmlns:w14="http://schemas.microsoft.com/office/word/2010/wordml" xmlns:v="urn:schemas-microsoft-com:vml" xmlns:wps="http://schemas.microsoft.com/office/word/2010/wordprocessingShape" xmlns:zz="urn:example:unknown" mc:Ignorable="w14 zz"><w:body>
<w:p w14:paraId="1A2B3C4D" w:rsidR="00AB12CD"><w:pPr><w:pStyle w:val="Heading1"/><w:framePr w:w="100"/><zz:odd a="1 &amp; 2"/></w:pPr><w:bookmarkStart w:id="0" w:name="top"/><w:r w:rsidRPr="00FF00FF"><w:rPr><w:b/><w14:glow w14:rad="63500"><w14:srgbClr w14:val="FF0000"/></w14:glow><w:em w:val="dot"/></w:rPr><w:t xml:space="preserve">Hello original </w:t><w:tab/><w:t>world &lt;ok&gt; é 😀</w:t></w:r><w:bookmarkEnd w:id="0"/></w:p>
<w:p><m:oMath><m:f><m:num><m:r><m:t>a</m:t></m:r></m:num><m:den><m:r><m:t>b</m:t></m:r></m:den></m:f></m:oMath><w:r><w:t xml:space="preserve"> after maths</w:t></w:r><w:ins w:id="7" w:author="Ann" w:date="2026-01-02T03:04:05Z"><w:r><w:t>inserted</w:t></w:r></w:ins><w:del w:id="8" w:author="Bo" w:date="2026-01-02T03:04:05Z"><w:r><w:delText>gone</w:delText></w:r></w:del></w:p>
<w:sdt><w:sdtPr><w:alias w:val="Picker"/><w14:checkbox><w14:checked w14:val="1"/></w14:checkbox></w:sdtPr><w:sdtContent><w:p><w:r><w:t>In a content control</w:t></w:r></w:p></w:sdtContent></w:sdt>
<w:p><w:r><mc:AlternateContent><mc:Choice Requires="wps"><w:drawing/></mc:Choice><mc:Fallback><w:pict><v:rect style="width:10pt;height:10pt"/></w:pict></mc:Fallback></mc:AlternateContent></w:r><w:r><w:fldChar w:fldCharType="begin"/></w:r><w:r><w:instrText xml:space="preserve"> DATE \\@ "yyyy" </w:instrText></w:r><w:r><w:fldChar w:fldCharType="separate"/></w:r><w:r><w:t>2026</w:t></w:r><w:r><w:fldChar w:fldCharType="end"/></w:r></w:p>
<w:tbl><w:tblPr><w:tblW w:w="0" w:type="auto"/></w:tblPr><w:tblGrid><w:gridCol w:w="2000"/></w:tblGrid><w:tr><w:tc><w:p><w:r><w:t>cell</w:t></w:r></w:p></w:tc></w:tr></w:tbl>
<!-- a comment --><zz:block xmlns:q="urn:q" q:x="y"><q:deep>kept <zz:i>mixed</zz:i> text</q:deep></zz:block><w:sectPr><w:pgSz w:w="11906" w:h="16838"/></w:sectPr></w:body></w:document>'''
P={'[Content_Types].xml':'<?xml version="1.0"?><Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types"><Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/><Default Extension="xml" ContentType="application/xml"/><Default Extension="png" ContentType="image/png"/><Default Extension="bin" ContentType="application/vnd.ms-office.vbaProject"/><Override PartName="/word/document.xml" ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml"/></Types>',
'_rels/.rels':'<?xml version="1.0"?><Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships"><Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="word/document.xml"/></Relationships>',
'word/document.xml':doc,'word/_rels/document.xml.rels':'<?xml version="1.0"?><Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships"><Relationship Id="rId9" Type="urn:example:mystery" Target="mystery/data.bin"/></Relationships>',
'word/mystery/data.bin':os.urandom(5000),'word/media/image1.png':png(),'customXml/item1.xml':'<x xmlns="urn:c">  spaces  </x>'}
with zipfile.ZipFile(src,'w',zipfile.ZIP_DEFLATED) as z:
    for k,v in P.items(): z.writestr(k,v)
print(subprocess.run([exe,src,dst,'original','CHANGED'],capture_output=True,text=True).stdout.strip())
a,b=zipfile.ZipFile(src),zipfile.ZipFile(dst); fails=0
def check(ok,n):
    global fails; print('PASS ' if ok else 'FAIL ',n); fails+=not ok
check(b.testzip() is None and a.namelist()==b.namelist(),'valid zip, same parts in the same order')
check(all(a.read(n)==b.read(n) for n in a.namelist() if n!='word/document.xml'),'every other part is byte-identical')
A,B=a.read('word/document.xml').decode(),b.read('word/document.xml').decode()
c=lambda s: ET.canonicalize(s,with_comments=True)
check(c(A)!=c(B),'document.xml changed'); check(c(A).replace('original','CHANGED')==c(B),'the one word is the ONLY difference in canonical XML')
root=lambda s: s.split('<w:document',1)[1].split('<w:body>')[0]  # excludes the line break after the XML declaration, which is not content
check(root(A)==root(B),'root element, namespaces and mc:Ignorable unchanged')
print(fails,'failed'); sys.exit(fails)
