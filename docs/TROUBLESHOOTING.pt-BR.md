# Diagnóstico de programas x86-64-v3 no Linux

[Visão geral](../README.pt-BR.md) · [English](TROUBLESHOOTING.md) · [Remover](../README.pt-BR.md#remover) · [Segurança](../SECURITY.md)

Este guia cobre a [v1.2.0](https://github.com/LEIQUIze/ponte-v3/releases/tag/v1.2.0). Use dados descartáveis. Troque `program` pelo caminho de um executável confiável. Nunca use o modo manual com JIT.

## Resultado incorreto

Pare de usar a saída mesmo se o programa terminou sem erro. No Ivy Bridge, LZCNT e TZCNT podem executar como outras instruções sem gerar falha. A busca pode chegar tarde a código novo, inclusive construtores de bibliotecas. Veja os [limites](../README.md#limits).

1. Preserve a entrada original. Compare um resultado determinístico com uma compilação nativa compatível da mesma versão, com as mesmas opções. O projeto também usa `qemu-x86_64 -cpu Haswell program` quando aplicável. Consulte as [limitações da referência](TESTING.md#when-a-reference-is-wrong).
2. `PONTE_V3=off program` pula a tradução automática nessa execução. Um binário exclusivo de v3 pode voltar a ser recusado. Isso por si só não gera uma referência nativa.
3. [Relate em privado](../SECURITY.md) qualquer divergência. Inclua versões e um exemplo mínimo sem dados pessoais. Nunca envie despejos de memória ou logs brutos. Um novo teste bem-sucedido não valida resultados anteriores.

## CPU ISA level is lower than required

Confira o executável e a biblioteca indicada pelo carregador. Se tiver binutils, inspecione o arquivo sem executá-lo.

```sh
readelf -n program
```

Procure uma propriedade GNU como `x86 ISA needed`. A Ponte trata v3 e não cobre v4. Mesmo sem essa marca, o programa ou uma biblioteca pode usar instruções ausentes. Confira as [flags e o hardware testado](../README.pt-BR.md#instrução-ilegal-no-linux).

## Illegal instruction (SIGILL)

Confira a instrução que falhou ou o alvo da compilação. AES-NI, RDRAND e AVX-512 ficam de fora. Evite registrar um programa só porque ele falhou.

Se você controla o executável e confirmou que usa v3 sem a marca, `ponte-v3 --remember program` grava um atributo usado no início automático. Desfaça com `ponte-v3 --forget program`. Uma falha em biblioteca pode deixar o executável principal sem marcação.

## Início automático

Depois da [instalação](../README.pt-BR.md#instalar-no-arch-linux), rode `ponte-v3 --status`. O serviço afeta o sistema inteiro.

| Observação | Próximo passo |
|---|---|
| `automatic starting: on` | O registro está ativo. Confira a saída separadamente. Executáveis estáticos e setuid ficam de fora. |
| Falta o recurso do kernel | Confira `CONFIG_BINFMT_MISC_BPF`, binfmt_misc e `cpuid_fault`. Reinstalar o pacote não acrescenta recursos ao kernel. |
| Desligado neste boot | Veja se foi usado `ponte.v3=off` ao iniciar. |
| Desligado após reiniciar serviço | Consulte `systemctl status ponte-v3.service`. Reiniciar systemd-binfmt pode apagar registros. Se já estava habilitado, tente `sudo systemctl restart ponte-v3.service`. |

Se o kernel recusou o registro, examine localmente `/run/ponte-v3.log`, se existir. Em caso de problema na inicialização, acrescente `ponte.v3=off` à linha do kernel por um boot. Depois [desative ou remova](../README.pt-BR.md#remover) a Ponte.

## O aplicativo ainda recusa a CPU

O programa pode consultar CPUID diretamente. Sem JIT e em máquina de teste, `ponte-v3 program` pode apresentar o nível v3. Se uma biblioteca faz a consulta, `ponte-v3 --cpuid all program` amplia a interceptação. Nenhum desses comandos muda o hardware.

Para reproduzir uma falha sem dados sensíveis, compare `PONTE_SLOW=on ponte-v3 program` com a execução comum. Uma diferença ajuda a investigar a tradução. `PONTE_LOG=on ponte-v3 program` mostra detalhes. Revise e remova dados pessoais antes de compartilhar. Use [Segurança](../SECURITY.md) para erros silenciosos e [Contribuição](../CONTRIBUTING.md) para os demais.
