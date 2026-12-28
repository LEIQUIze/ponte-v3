# Ponte-v3 — programas x86-64-v3 no Linux sem AVX2

[English](README.md) · [Compatibilidade](#instrução-ilegal-no-linux) · [Diagnóstico](docs/TROUBLESHOOTING.pt-BR.md) · [Instalação](#instalar-no-arch-linux) · [Remoção](#remover) · [Segurança](SECURITY.md)

Se um programa Linux exige AVX2 e sua CPU tem AVX, mas não AVX2, procure primeiro uma compilação compatível. Quando só há um binário x86-64-v3, a Ponte pode traduzir instruções como AVX2, FMA e BMI e deixar o restante rodar nativamente. Os testes cobrem um único processador Intel Ivy Bridge.

> **Prévia experimental v1.2.0 — risco de resultado incorreto sem aviso.** Evite dados importantes, JIT e plug-ins carregados depois da inicialização. Confira os [limites](#antes-de-instalar-leia-isto). Se a saída divergir, pare e [relate em privado](SECURITY.md).

## Instrução ilegal no Linux

| Sintoma | Primeiro passo |
|---|---|
| `CPU ISA level is lower than required` | Confira se o programa ou uma biblioteca exige v3 ou v4. A Ponte não cobre v4. |
| `Illegal instruction` (SIGILL) | Confira os requisitos e as bibliotecas. Só a mensagem não prova que falta AVX2. |
| O programa abre, mas o resultado muda | Descarte a saída e siga o [diagnóstico de erro silencioso](docs/TROUBLESHOOTING.pt-BR.md#resultado-incorreto). |

Confira as instruções que o Linux expõe à aplicação.

```sh
grep -m1 '^flags' /proc/cpuinfo
```

Com `avx2`, procure outra causa antes de usar a Ponte. Sem `avx`, esta versão não serve. Ter `avx` sem `avx2` é só um primeiro filtro. A compilação usa F16C e FSGSBASE. Sandy Bridge exigiria mudanças e os processadores AMD não foram testados.

## Como funciona a emulação de AVX2

A Ponte traduz sequências de instruções ausentes para código que a CPU consegue executar. Um [emulador por software](docs/ARCHITECTURE.md) trata as instruções que o tradutor não consegue processar. A CPU continua sem AVX2 nativo.

## Antes de instalar, leia isto

O Ivy Bridge não recusa duas dessas instruções (LZCNT e TZCNT): ele as executa **com outro resultado e sem nenhum erro**. A Ponte precisa achar cada uma antes que ela rode. Nos
157 programas e bibliotecas testados nenhuma escapou, mas isso é evidência, não prova, e há situações conhecidas em que a busca pode chegar tarde. Elas estão em
[Limits](README.md#limits). Use uma versão nativa para resultados importantes.

O projeto é **experimental**. No i3-3227U com Arch Linux, kernel 7.3 e glibc 2.44, foram verificadas 545 formas de instrução e 95 execuções de programas. O QEMU foi a referência de 92 execuções e versões comuns das outras três. Veja os [métodos e limites](docs/TESTING.md).

## Instalar no Arch Linux

O início automático exige systemd, `cpuid_fault` e um kernel com `CONFIG_BINFMT_MISC_BPF`. A biblioteca altera o código em memória. A ativação do serviço afeta o sistema inteiro. Use uma máquina de teste com glibc comum. Binários estáticos, glibc compilada para v3 e AVX-512 ficam de fora.

Em uma pasta vazia, baixe o pacote abaixo e `SHA256SUMS` da [prévia v1.2.0](https://github.com/LEIQUIze/ponte-v3/releases/tag/v1.2.0). Só instale se aparecer `OK` para o pacote exato.

```sh
sha256sum -c SHA256SUMS --ignore-missing
```

```sh
sudo pacman -U ponte-v3-1.2.0-1-x86_64.pkg.tar.zst
```

Para um teste manual em uma CPU compatível, use `ponte-v3 programa` com o caminho de um executável confiável no lugar de `programa`. Evite JIT. Para ativar o início automático no sistema de teste, rode

```sh
sudo systemctl enable --now ponte-v3.service
ponte-v3 --status
```

`automatic starting: on` confirma o registro. Se estiver desligado, veja [como interpretar o estado](docs/TROUBLESHOOTING.pt-BR.md#início-automático). Compare a saída de um programa v3 conhecido com a de uma compilação nativa para a mesma entrada descartável. Se divergir, pare e [relate em privado](SECURITY.md), sem anexar despejos de memória.

O aprendizado opcional pode examinar vários despejos de memória recentes do próprio usuário após `SIGILL` e marcar executáveis elegíveis para tradução automática. A análise é local. Para ativá-lo, use `systemctl --user enable --now ponte-v3-learn.path`.

## Remover

Para pular a tradução automática durante um boot, acrescente `ponte.v3=off` à linha do kernel.

| Para | Rode |
|---|---|
| pular a tradução automática uma vez | `PONTE_V3=off programa` |
| desativar o início automático | `sudo systemctl disable --now ponte-v3` |
| desinstalar | `systemctl --user disable --now ponte-v3-learn.path` (só se você ligou o aprendizado) e `sudo pacman -R ponte-v3` |

Após a remoção, pode ficar o arquivo de controle do aprendizado em `$XDG_STATE_HOME/ponte-v3`, por padrão `~/.local/state/ponte-v3`. O horário de modificação indica a última verificação. As marcações `user.ponte-v3` ficam nos executáveis. Para retirar uma, use `ponte-v3 --forget programa` antes de desinstalar.

O pré-lançamento só oferece pacote para Arch Linux. Em outras distribuições, veja como [compilar](README.md#install). Se algo der errado, comece por
[diagnóstico em português](docs/TROUBLESHOOTING.pt-BR.md).

[Arquitetura](docs/ARCHITECTURE.md) · [Histórico de versões](CHANGELOG.md) · [Política de segurança](SECURITY.md)

## Ajudar

O que mais falta são relatos de **outros processadores**: há um [formulário](https://github.com/LEIQUIze/ponte-v3/issues/new/choose) para isso. [CONTRIBUTING.md](CONTRIBUTING.md)
explica como contribuir, mesmo sem um processador antigo.

Licença: [GPL-3.0-or-later](COPYING). A única exceção é `src/ponte.bpf.c`, que roda dentro do kernel e está sob a GPL-2.0-or-later. O projeto é feito com ajuda de IA, como explica
[AUTHORS.md](AUTHORS.md).
