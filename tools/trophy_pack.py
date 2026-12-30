# SPDX-License-Identifier: MIT
"""Trophy pack of the TROPHIES laboratory:  trophy_pack.py <icon.png> <out.trp>"""
import hashlib,struct,sys
icon=open(sys.argv[1],"rb").read()
def conf(title):
    rows=[("P","no",-1,"Todo","Los demás trofeos"),("B","no",0,"Primer paso","Llegar aquí"),("G","yes",0,"Secreto &amp; más","Nadie lo sabe"),("S","no",-1,"Aparte","No cuenta para el platino")]
    x=f'<!--Sce-Np-Trophy-Signature: none-->\n<trophyconf version="1.1"><npcommid>PS3NX2LAB_00</npcommid><title-name>{title}</title-name><title-detail>Cuatro trofeos</title-detail>\n'
    for i,(k,h,p,n,d) in enumerate(rows): x+=f' <trophy id="{i:03}" hidden="{h}" ttype="{k}" pid="{p:03}">\n  <name>{n}</name>\n  <detail>{d}</detail>\n </trophy>\n'
    return (x+"</trophyconf>\n").encode()
files=[("TROPCONF.SFM",conf("Laboratorio")),("TROP.SFM",conf("Neutral")),("TROP_01.SFM",conf("Laboratory")),("TROP_05.SFM",conf("Otro")),("ICON0.PNG",icon)]+[(f"TROP{i:03}.PNG",icon[:len(icon)]) for i in range(4)]
table,data,at=b"",b"",64+64*len(files)
for name,body in files:
    data+=bytes(-(at+len(data))%16)
    table+=struct.pack(">32sQQI12x",name.encode(),at+len(data),len(body),0); data+=body
head=struct.pack(">IIQIII",0xdca24d00,1,at+len(data),len(files),64,0)
sha=hashlib.sha1(head+bytes(36)+table+data).digest()
open(sys.argv[2],"wb").write(head+sha+bytes(16)+table+data)
