# ponte-v3

[English](README.md) (página principal e mais atualizada) · **[Baixar](https://github.com/LEIQUIze/ponte-v3/releases)** · [Relatar um problema](https://github.com/LEIQUIze/ponte-v3/issues/new/choose) (pode ser em português)

Roda programas de Linux compilados para **x86-64-v3** (AVX2, FMA, BMI) em processadores que têm AVX mas não têm AVX2, como os Intel Ivy Bridge de 2012. São os programas que hoje
param com `CPU ISA level is lower than required` ou `Illegal instruction`. Só as instruções que faltam são traduzidas; o resto continua nativo.

**É tradução, não suporte de hardware.** O processador não ganha AVX2. Os programas testados dão o resultado certo, alguns na velocidade nativa e outros a menos da metade dela.

**Serve para você?** Rode `grep -o -w -m1 avx2 /proc/cpuinfo`. Se aparecer `avx2`, você não precisa disto. Se não aparecer nada, mas `grep -o -w -m1 avx /proc/cpuinfo` mostrar
`avx`, pode ajudar.

## Antes de instalar, leia isto

O Ivy Bridge não recusa duas dessas instruções (LZCNT e TZCNT): ele as executa **com outro resultado e sem nenhum erro**. O ponte precisa achar cada uma antes que ela rode. Nos
157 programas e bibliotecas testados nenhuma escapou, mas isso é evidência, não prova, e há situações conhecidas em que a busca pode chegar tarde. Elas estão em
[Limits](README.md#limits). Para resultados que importam, compare com uma versão comum do programa pelo menos uma vez.

O projeto é **experimental** e foi testado em um único processador (i3-3227U).

## Instalar no Arch Linux

Baixe o pacote e o `SHA256SUMS` da [versão mais recente](https://github.com/LEIQUIze/ponte-v3/releases) e rode:

```sh
sha256sum -c SHA256SUMS --ignore-missing
sudo pacman -U ponte-v3-*-x86_64.pkg.tar.zst
sudo systemctl enable --now ponte-v3.service
```

`ponte-v3 --status` deve dizer `automatic starting: on`. Daí em diante não há nada a fazer: o programa que antes era recusado simplesmente abre.

| Para | Rode |
|---|---|
| rodar um programa sem o ponte | `PONTE_V3=off programa` |
| desligar tudo | `sudo systemctl disable --now ponte-v3` |
| desinstalar | `systemctl --user disable --now ponte-v3-learn.path` (só se você ligou o aprendizado) e `sudo pacman -R ponte-v3` |

Depois de desinstalar pode sobrar a pasta `~/.local/state/ponte-v3`, com as anotações do aprendizado; pode apagá-la.

Para outras distribuições não há pacote, porque ninguém testou: veja como [compilar](README.md#install). Se algo der errado, comece por
[docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md).

## Ajudar

O que mais falta são relatos de **outros processadores**: há um [formulário](https://github.com/LEIQUIze/ponte-v3/issues/new/choose) para isso. [CONTRIBUTING.md](CONTRIBUTING.md)
explica como contribuir, mesmo sem um processador antigo.

Licença: [GPL-3.0-or-later](COPYING). A única exceção é `src/ponte.bpf.c`, que roda dentro do kernel e está sob a GPL-2.0-or-later. O projeto é feito com ajuda de IA, como explica
[AUTHORS.md](AUTHORS.md).
