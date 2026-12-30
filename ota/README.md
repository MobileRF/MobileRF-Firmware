# MobileRF 线上固件

[版本清单](https://www.tuneecu.vip/mobilerf/ota/latest.json) 适用于 mobilerf-esp32c3。固件文件名由客户端根据清单的 version 生成，例如 MobileRF-0.4.3.bin。Nginx 按 Accept-Encoding 返回预压缩的 gzip 或原始文件。size、sha256 都对应解压后的签名镜像，gzipSize 为压缩字节数。BLE 协议、断点和板端验签均使用原始镜像。

## 发布

在固件仓库根目录激活 ESP-IDF 环境，更新 version.txt 后运行以下命令。需要本地原签名私钥及服务器 SSH 和 sudo 权限。私钥只在本机验签。

```sh
IDF_TARGET=esp32c3 idf.py build
OTA_HOST=deploy@example.org ./ota/publish.sh
curl -fsS https://www.tuneecu.vip/mobilerf/ota/latest.json
curl -fsS --compressed "https://www.tuneecu.vip/mobilerf/ota/MobileRF-$(cat version.txt).bin" | cmp - build/mobilerf.bin
```

发布脚本在服务器核对上传内容，先放置固件，再原子替换清单。保留历史版本供正在升级的手机使用。禁止覆盖同版本的不同镜像及回退清单版本。修复已发布固件时提高版本号重新构建并发布。

## 服务器

在 www.tuneecu.vip 的 HTTPS server 内 include /etc/nginx/snippets/mobilerf-ota.conf（本目录 nginx.conf），使用 /var/www/mobilerf/ota/，要求 Nginx 启用 gzip_static 模块。修改配置后先 nginx -t，再 reload。日常发布无需重载。请将 OTA_HOST 设为你自己的服务器。自建服务时同步修改两个客户端的清单地址，验证命令也应替换为自己的域名。
