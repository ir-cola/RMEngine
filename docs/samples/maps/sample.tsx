<?xml version="1.0" encoding="UTF-8"?>
<tileset version="1.10" tiledversion="1.10.2" name="tiles" tilewidth="16" tileheight="16" tilecount="16" columns="8">
 <image source="tiles.png" width="128" height="32"/>
 <tile id="0">
  <properties><property name="kind" value="grass"/></properties>
  <objectgroup><object id="1" x="0" y="0" width="16" height="16"/></objectgroup>
 </tile>
 <tile id="1"><objectgroup><object id="1" x="0" y="0" width="16" height="16"/></objectgroup></tile>
 <tile id="2">
  <properties><property name="breakable" type="bool" value="true"/><property name="hp" type="int" value="3"/></properties>
  <objectgroup><object id="1" x="0" y="0" width="16" height="16"/></objectgroup>
 </tile>
 <tile id="3"><objectgroup><object id="1" x="0" y="8" width="16" height="8"/></objectgroup></tile>
 <tile id="4"><objectgroup><object id="1" x="0" y="0" width="16" height="16"/></objectgroup></tile>
 <tile id="8">
  <animation>
   <frame tileid="8" duration="150"/><frame tileid="9" duration="150"/><frame tileid="10" duration="150"/><frame tileid="11" duration="150"/>
  </animation>
 </tile>
</tileset>
