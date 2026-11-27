# Release (fase 7)

## Artefatos

| Arquivo | Uso |
|---|---|
| `AudioSwitch-<ver>-windows-x64-portable.zip` | `AudioSwitch.exe` + avisos. Exige WebView2 no Windows |
| `AudioSwitch-<ver>-windows-x64-setup.exe` | NSIS offline, pode instalar o WebView2 |
| `AudioSwitch-<ver>-windows-x64-cli.zip` | `audioswitch-cli.exe` + avisos. Sem WebView2 |
| `SHA256SUMS.txt` | Hashes e revisão git do mesmo build |

Produção: `docs/BUILD.md` e `scripts/package-release.ps1`. Conferência de layout: `scripts/check-release-layout.ps1`. Link estático: `scripts/check-static-link.ps1`.

## Matriz de aceite em Windows limpo

Ainda precisa ser executada numa máquina ou VM **sem** ferramentas de build, com rede desligada depois da cópia dos artefatos:

1. Instalar pelo NSIS (offline) e abrir o app.
2. Extrair o zip portátil numa máquina que já tenha WebView2; abrir o exe.
3. Rodar `audioswitch-cli probe` num WAV Unicode e num arquivo inválido.
4. Sincronizar um par local e conferir a saída MKV.
5. Conferir que não há `ffmpeg.exe` / `mkvmerge.exe` / Python / Node no PATH do usuário e que o app não os inicia.
6. Arquivar `SHA256SUMS.txt`, revisão git e notas da VM.

Enquanto essa matriz não for arquivada, o gate da fase 7 permanece **aberto**.
