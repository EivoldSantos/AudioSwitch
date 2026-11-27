# Build e distribuição

## FFmpeg

O `scripts/build-ffmpeg.sh` usa `--disable-autodetect`, então cada recurso precisa ser habilitado explicitamente. Mudanças por fase:

| Fase | Flags | Dependência de build | Runtime |
|---|---|---|---|
| G0 | Remover `--disable-x86asm` | NASM no MSYS2 | Nenhum |
| G0 | `--enable-libdav1d` | dav1d estático `/MT`, vendorizado em `native/dav1d` | Nenhum |
| G1 | `--enable-d3d11va` e `--enable-hwaccel=h264_d3d11va2,hevc_d3d11va2,av1_d3d11va2,vp9_d3d11va2,mpeg2_d3d11va2,vc1_d3d11va2,wmv3_d3d11va2` | SDK do Windows (já presente no MSVC) | `d3d11.dll` e `dxgi.dll`, carregados com `LoadLibrary` |
| G5 | `scale_d3d11` adicionado à lista de `--enable-filter` | Nenhuma | Igual ao G1 |
| G5 | `--enable-mediafoundation` e `--enable-encoder=h264_mf` | SDK do Windows | `mfplat.dll` e MFTs do sistema |
| G5 | `--enable-ffnvcodec --enable-nvenc` e `--enable-encoder=h264_nvenc` | nv-codec-headers (MIT), vendorizado | `nvEncodeAPI64.dll` e `nvcuda.dll` do driver NVIDIA, carregados sob demanda |
| G5 | `--enable-amf` e `--enable-encoder=h264_amf` | Cabeçalhos AMF (MIT), vendorizados | `amfrt64.dll` do driver AMD, carregado sob demanda |
| G6 (opcional) | `--enable-libvpl` e `--enable-encoder=h264_qsv` | oneVPL dispatcher (MIT) estático | Runtime VPL do driver Intel |

Observações:

- Os hwaccels `*_d3d11va2` usam `AV_PIX_FMT_D3D11`, o formato da API atual; os `*_d3d11va` antigos não são necessários.
- O filtro `scale_d3d11` existe no checkout vendorizado (`libavfilter/vf_scale_d3d11.c`) e depende só de `d3d11va`.
- `cuda_nvcc` e `cuda_sdk` são `nonfree` no FFmpeg e não podem entrar. NVDEC por CUDA e `scale_cuda` ficam fora enquanto D3D11VA atender.
- O mux da fase 4 força a ligação de muxers e encoders com símbolos externos (`mux.cpp:37-45`). Encoders e hwaccels novos precisam da mesma referência para não serem descartados pelo `/OPT:REF`.
- Registre as flags no CI e atualize [NATIVE_SOURCES](../../NATIVE_SOURCES.md) com nv-codec-headers, AMF, dav1d e, se usado, oneVPL.

## OpenCV (só nível 3)

`build-opencv.sh` hoje desliga OpenCL. O nível 3 liga `WITH_OPENCL=ON` sem SDK: o OpenCV inclui os cabeçalhos e carrega `OpenCL.dll` dinamicamente. Isso acrescenta o módulo `core` com kernels OpenCL e aumenta o binário em poucos MB. A rota CUDA, se um dia adotada, é um artefato separado ([05](05-redimensionamento-e-comparacao.md)).

## Licenças

- Todas as dependências novas são MIT ou BSD e compatíveis com a intenção GPL-2.0-or-later do AudioSwitch e com o FFmpeg LGPL sem `--enable-gpl` ([NOTICE](../../../legal/NOTICE.md)).
- `libx264` continua fora. O preview usa encoders de hardware e o `h264_mf` do Windows.
- Atualize `legal/NOTICE.md` com os avisos de nv-codec-headers, AMF, dav1d e oneVPL.

## DLLs de driver e gate de release

O gate 4 de [13 · Build](../13-build-e-distribuicao.md) exige ausência de DLLs de mídia distribuídas à parte. As DLLs desta especificação vêm do Windows ou do driver da GPU, não do instalador, e são exceções legítimas de plataforma:

| DLL | Origem |
|---|---|
| `d3d11.dll`, `dxgi.dll`, `mfplat.dll`, `mf.dll`, MFTs de vídeo | Windows |
| `nvcuda.dll`, `nvEncodeAPI64.dll` | Driver NVIDIA |
| `amfrt64.dll` | Driver AMD |
| `libmfx64-gen.dll` / runtime VPL | Driver Intel |
| `OpenCL.dll` | Driver da GPU (só nível 3) |

O teste em Windows limpo também roda numa VM sem GPU, para provar que nenhuma dessas DLLs é obrigatória e que a ausência delas leva à CPU sem erro.
