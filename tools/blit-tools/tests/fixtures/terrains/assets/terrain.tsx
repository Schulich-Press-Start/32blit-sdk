<?xml version="1.0" encoding="UTF-8"?>
<tileset version="1.10" tiledversion="1.10.2" name="Original geometric swatches" tilewidth="8" tileheight="8" tilecount="8" columns="4">
 <image source="atlas.png" trans="ff00ff" width="32" height="16"/>
 <tile id="0"><properties><property name="solid" type="bool" value="true"/><property name="decorative" type="bool" value="true"/></properties></tile>
 <tile id="1"><properties><property name="solid" type="bool" value="false"/><property name="ladder" type="bool" value="true"/></properties></tile>
 <tile id="7" type="water_cycle"><animation><frame tileid="6" duration="90"/><frame tileid="7" duration="110"/></animation></tile>
 <wangsets>
  <wangset name="Ground corners" type="corner" tile="2">
   <wangcolor name="Dirt" color="#aa6633" tile="0" probability="1"/>
   <wangcolor name="Water" color="#2244aa" tile="7" probability="1"/>
   <wangtile tileid="0" wangid="0,1,0,1,0,1,0,1"/>
   <wangtile tileid="1" wangid="0,2,0,2,0,2,0,2"/>
   <wangtile tileid="2" wangid="0,1,0,2,0,2,0,1"/>
  </wangset>
  <wangset name="Road edges" type="edge" tile="3">
   <wangcolor name="Road" color="#ff777777" tile="3" probability="1"/>
   <wangcolor name="Grass" color="#448844" tile="-1" probability="1"/>
   <wangtile tileid="3" wangid="1,0,1,0,1,0,1,0"/>
   <wangtile tileid="4" wangid="1,0,2,0,1,0,2,0"/>
  </wangset>
  <wangset name="Mixed paths" type="mixed" tile="5">
   <wangcolor name="Path" color="#ccaa66" tile="5" probability="1"/>
   <wangcolor name="Field" color="#88bb44" tile="6" probability="1"/>
   <wangtile tileid="5" wangid="1,1,1,1,1,1,1,1"/>
   <wangtile tileid="6" wangid="2,2,2,2,2,2,2,2"/>
   <wangtile tileid="7" wangid="1,2,1,2,2,1,2,1"/>
  </wangset>
 </wangsets>
</tileset>
