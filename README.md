# modbus-realy

A Modbus TCP relay for slow devices. The relay uses a single connection to
read a block of data from the device and caches the result. Multiple clients
can read the cached block concurrently without waiting for the device to
respond to each request.

## Author

Salvatore Dello Iacono

## License

Licensed under the [GNU General Public License, version 3](LICENSE).
