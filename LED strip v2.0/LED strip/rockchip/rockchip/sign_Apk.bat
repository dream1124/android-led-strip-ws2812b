@echo off
@echo 寻找apk
for %%i in (*.apk) do (set apkname=%%i )
@echo apkname : %apkname%
@echo 开始签名啦

java -jar   ./signapk.jar   ./platform.x509.pem  ./platform.pk8   %apkname%  signed_802_803_914_915_917_%apkname%  

@echo 开始安装
adb install -r signed_802_803_914_915_917_%apkname% 
