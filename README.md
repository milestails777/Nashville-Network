Nashville Network - Browser for Windows 95/NT 4.0

Welcome to my project called Nashville. This site is the attempt to make a browser more accessible for NT 4.0 Computers.
For the try, we're trying to implement a new protocols into this browser to use a sites like Google even on 1996's computers.

System Requirements
  - Windows NT 4.0 Service Pack 6a with a new updated protocol like:
      - Windows NT 4.0 Option Pack 
      - Windows NT 4.0 Resource Kit
  - Intel Pentium Pro / Pentium II or higher
  - at least 128 MB of RAM 
  - правильные дата и время (иначе сертификаты будут отклоняться)

КЛАВИШИ
  Enter - перейти, F5 - обновить, F6 - адресная строка,
  стрелки / PageUp / PageDown / Home / End - прокрутка

ЧТО ЕСТЬ
  HTTP/1.1, HTTPS (TLS 1.2 и 1.3) без системных библиотек шифрования,
  проверка сертификатов (корни Mozilla встроены; свои можно положить
  в cacert.pem рядом с exe), редиректы, HTML и CSS (движок litehtml),
  картинки PNG/JPEG/GIF/BMP, ссылки, история назад/вперёд.

ЧЕГО НЕТ
  JavaScript, форм и полей ввода, cookie, кэша, прокси, скачивания файлов,
  HTTP/2 и HTTP/3, gzip, WebP и SVG, остановки загрузки,
  кириллических доменов (только punycode).
  Градиенты рисуются одним цветом, GIF не анимируется.
  Пока страница грузится, новый переход не начинается.

ПРОВЕРЕНО
  Только в Wine 9.0 в режиме NT 4.0 на локальном сервере (TLS 1.3, TLS 1.2,
  отказ при чужом сертификате). На настоящей NT 4.0 не запускалось.
  Wine содержит функции, которых в NT 4 нет, поэтому это не гарантия.

СБОРКА (Linux, пакет g++-mingw-w64-i686-win32)
  ./build.sh путь/к/litehtml-0.10 путь/к/mbedtls-3.6.8
  ./check_imports.sh
  Перед сборкой нужны src/stb_image.h (github.com/nothings/stb) и
  gen/cacert.h - уже лежат в архиве.

ЛИЦЕНЗИИ: см. папку licenses.
