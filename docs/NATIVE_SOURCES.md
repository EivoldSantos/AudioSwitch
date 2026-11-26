# Fontes nativos

| Componente | Origem | Revisão do checkout |
|---|---|---|
| FFmpeg | https://github.com/FFmpeg/FFmpeg | `17de9f85972c89b5dd81378bea7b80b67b3af7f0` |
| MKVToolNix | https://codeberg.org/mbunkus/mkvtoolnix | `749dea4c263627af8a9768d8af2a7d5718983c54` |
| libEBML | https://github.com/Matroska-Org/libebml | `3c0b5b827f237fc6a816b0dace2f56d746f502ff` |
| libMatroska | https://github.com/Matroska-Org/libmatroska | `05422799359d13347352c51e937c4aa96a78bc9c` |
| fmt | https://github.com/fmtlib/fmt | `407c905e45ad75fc29bf0f9bb7c5c2fd3475976f` |

Os fontes foram copiados dos checkouts locais sem os metadados Git. O build atual usa as bibliotecas do FFmpeg e os cabeçalhos nlohmann/json que já acompanham o MKVToolNix. A integração do muxer Matroska e o build OpenCV continuam pendentes.
