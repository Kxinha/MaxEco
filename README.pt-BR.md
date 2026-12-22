# MaxEco

**Abra o MaxEco pelo menu de aplicativos para ver o painel Qt.** A bandeja mantém os atalhos de economia. No terminal, `maxeco --show` abre o painel mesmo quando o ícone já está rodando. O início automático no login mantém só a bandeja.

Ao abrir o painel, o MaxEco consulta em paralelo o arquivo `packages/VERSION` na branch `main` do [GitHub](https://github.com/Kxinha/MaxEco/tree/main/packages) e do [GitLab](https://gitlab.com/kxinha/MaxEco/-/tree/main/packages). Se houver uma versão mais nova, a janela Qt oferece **Update now** ou **Later**. O app baixa o pacote da distro, confere o SHA256 e solicita a autorização do sistema para instalá-lo. Feche o painel para a bandeja reiniciar com a nova versão. A verificação diária da bandeja é opcional e independente da consulta ao abrir o painel.

[English](README.md)

Instalação numa linha só, no Arch, Debian, Ubuntu, Fedora, openSUSE e derivados:

```sh
curl -fsSL https://raw.githubusercontent.com/Kxinha/MaxEco/main/install.sh | bash
```

O menu da bandeja:

| Opção | O que faz |
|---|---|
| **0% Off**, **10%** ... **90%**, **100% Max** | Nível geral para CPU, GPU e ventoinhas compatíveis. A rodinha do mouse em cima do ícone também troca, 10 % por clique, pra baixo em direção aos 100 % e pra cima em direção aos 0 % |
| **Hardware Controls…** | Abre o painel Qt 6. Clique em **Only this** na linha da GPU, ajuste a porcentagem e clique em **Apply** para limitar apenas o vídeo. |
| **60 Hz Screens at 100%** | Desmarcada por padrão. Marcada, todo monitor acima de 60 Hz vai pra 60 Hz enquanto os 100 % estiverem ligados. Trocar a taxa deixa a tela preta por um ou dois segundos, por isso é opcional |
| **Start With System** | Abre o ícone junto com o login. O nível que estava ligado quando você saiu ou desligou o PC volta sozinho |
| **Check for Updates** | Baixa a versão nova, confere o SHA256, instala e reabre o ícone no mesmo nível. **Check for Updates Every Day** faz a procura sozinho |
| **Quit** | Sempre volta pro 0 % primeiro e depois fecha o programa |

O ícone enche conforme o nível. Só o contorno cinza em 0 %, uma folha verde que enche de baixo pra cima 10 % por passo, e toda acesa, com brilho, em 100 %. Ele nunca pisca nem tem animação.

![O ícone da bandeja de 0 % a 100 %, num painel escuro e num claro](docs/tray-icons.png)

Quem vem da 1.3 ou mais antiga, o Eco vira 50 % e o MaxEco vira 100 %.

## Controles por componente na versão 1.5

O MaxEco usa inglês independentemente do idioma do sistema. O painel só roda enquanto está aberto. **Only this** zera os outros ajustes e sugere 50% se o controle estava em zero. Você pode combinar os controles antes de aplicar. **Reset all** seguido de **Apply** equivale a **0% Off**. **Apply** mantém o painel aberto. Clique no **X** para voltar à bandeja e descartar só as edições ainda não aplicadas.

| Controle | Efeito |
|---|---|
| CPU | Limita a frequência máxima e ajusta a política de energia. |
| GPU | Aplica os limites disponíveis nas placas AMD e NVIDIA em conjunto. Inclui a VRAM quando a NVIDIA oferece esse controle. |
| RAM | Limita a frequência do controlador de memória aos passos publicados pelo driver em [devfreq](https://www.kernel.org/doc/Documentation/ABI/testing/sysfs-class-devfreq). Só aparece habilitado em controladores compatíveis. Não limita a quantidade de RAM disponível. |
| SSD | Escolha **um controlador NVMe PCIe** pelo modelo, nome e final do número de série. A opção permite [economia em repouso](https://docs.kernel.org/power/runtime_pm.html) para esse controlador e todos os seus namespaces. Não limita velocidade nem altera HDs ou SSDs SATA. O modo `auto` já permite essa economia. |
| Ventoinhas | Aplica a curva de temperatura descrita abaixo em chips compatíveis. |

O perfil personalizado desativa a rodinha e não aciona a opção de 60 Hz. Para voltar ao modo geral, escolha um percentual na bandeja. RAM e SSD só entram por escolha explícita. O ícone acompanha o maior ajuste e a dica mostra os componentes escolhidos. Ao retirar um componente do perfil, o MaxEco restaura os valores que salvou quando você o ativou. Cada nova ativação registra os valores atuais. A retomada e o próximo login mantêm a seleção.

Sem Qt 6 Widgets, use os níveis gerais ou o comando `systemctl start maxeco-level@c0.80.0.0.0.service` para aplicar 80% só na GPU. A ordem é CPU, GPU e RAM (0 a 100), NVMe (0 ou o identificador de 12 dígitos de `/usr/lib/maxeco/maxeco-helper drives`) e ventoinhas (0 ou 1). Use `systemctl stop maxeco.service` para desfazer. Os comandos externos não gravam o perfil de login.

## Níveis gerais

N % quer dizer que cada limite anda N % do caminho entre onde estava (0 %) e o menor valor que o hardware aceita (100 %).

| Parte | N % (1 a 99) | 100 % |
|---|---|---|
| Processador (qualquer driver cpufreq, amd-pstate, intel_pstate, acpi-cpufreq) | frequência máxima N % do caminho entre o clock mais alto e o mais baixo (num Ryzen 7 9800X3D, 4,80 GHz em 10 %, 2,94 GHz em 50 %, 1,07 GHz em 90 %). Governor `powersave`, preferência de energia `balance_performance` até 33 %, `balance_power` até 66 %, `power` acima disso. Drivers sem preferência de energia (acpi-cpufreq) usam `schedutil` no lugar do `performance`, porque o `powersave` deles prende o clock no mínimo | frequência máxima = a menor, governor `powersave`, preferência de energia `power` |
| Vídeo AMD (amdgpu) | limite de energia N % do caminho entre o padrão e o mínimo. Uma placa sem monitor e sem limite de energia (um vídeo integrado parado) vai pra `low` | limite de energia no mínimo e `power_dpm_force_performance_level = low` |
| Vídeo NVIDIA (pela NVML, a biblioteca do próprio driver) | limite de energia N % do caminho entre o padrão e o mínimo da placa, clocks de núcleo e memória limitados N % do caminho pra baixo (arredondados pro próximo clock que a placa tem) | limite de energia no mínimo, clocks de núcleo e memória travados nos menores valores |
| Fans da placa-mãe (chips Nuvoton nct67xx, da maioria das placas ASUS, MSI e ASRock) | cada fan que está girando ganha uma curva silenciosa gravada no próprio chip, seguindo a temperatura do processador. 35 % até 55 °C, 60 % em 70 °C, 100 % a partir de 80 °C | a mesma curva |
| Fans da placa de vídeo NVIDIA | ficam como estavam | ficam como estavam |
| Monitores | não mexe | não mexe, ou 60 Hz com a opção acima |

A porcentagem representa a intensidade do limite. O consumo depende da carga e do hardware. O MaxEco não ajusta tensões diretamente.

Evite programas concorrentes. Na NVIDIA, o MaxEco restaura o limite de potência e destrava os clocks que limitou. Travas anteriores de outros programas podem precisar ser reaplicadas.

Trocar de nível vai direto de um pro outro, sem passar pelo 0 %, e uma curva de fan que já está rodando não é gravada de novo.

Antes de mudar qualquer coisa, o helper root grava os valores atuais em `/run/maxeco/state`. O **0%** escreve esses valores de volta. O `/run` fica na memória, então um reboot (ou queda de luz) sempre começa limpo, nada é alterado no disco.

As curvas das fans rodam dentro do chip das fans, não num programa. Então elas continuam acelerando as fans se algo esquentar, mesmo com o MaxEco fechado ou travado. Se o chip recusar a curva, aquela fan volta para 100 %.

O MaxEco deixa as ventoinhas da GPU a cargo da placa ou do programa que já as controlava.

Os monitores são a única parte que o KDE lembra depois de um reboot. Por isso, quando a opção de 60 Hz é usada, a bandeja guarda os modos anteriores em `~/.config/maxeco/display`. Se o PC for desligado em 100 % com os monitores em 60 Hz, o próximo login devolve os modos (a bandeja faz isso quando abre junto com o sistema, senão uma pequena entrada de autostart, `maxeco --restore-display`, que se apaga depois). O GNOME não tem uma ferramenta de linha de comando para isso, então lá a opção não faz nada.

Não mexe, de propósito, no perfil do power-profiles-daemon, na chave de boost/turbo (o power-profiles-daemon escreve o boost de cada núcleo por conta própria, e o limite de frequência já impede o turbo), no ASPM do PCIe nem na economia de energia do USB.

### Medido

Ryzen 7 9800X3D + RTX 3060 Ti, com o Roblox aberto em segundo plano (uma cena leve), média de 8 segundos, medido na 1.2 (o Eco dela ficava entre os 50 % e os 80 % de hoje, o MaxEco dela é o 100 % de hoje):

| | 0 % | Eco antigo | 100 % |
|---|---|---|---|
| Processador, pacote inteiro (RAPL) | 38,8 W | 28,5 W | 23,9 W |
| Placa de vídeo (NVML) | 106,5 W | 57,1 W | 33,7 W |
| Uso da placa de vídeo | 16 % | 31 % | 98 % |

Em 100 % a placa de vídeo trabalha a 98 % só pra mostrar essa cena leve, por isso os jogos ficam lentos nele (uns 30 FPS no Roblox). Os níveis mais baixos deixam bastante folga. Com o Roblox na frente e em movimento, o 100 % levou a placa de 164,9 W para 32,4 W.

O número do processador não desce muito mais nesse chip, a maior parte dos 24 W é o die de I/O. Os núcleos em si caem para 0,2 W em 100 %.

## Quanto pesa

A bandeja é escrita em C **sem nenhuma biblioteca C**, com chamadas de sistema próprias, um cliente D-Bus mínimo próprio e nada mais. O binário tem ~41 KB.

| | |
|---|---|
| Memória (RSS, PSS e privada são iguais) | 72–76 KiB (teste em Podman) |
| CPU parado | 0 (dorme em `ppoll()` e só acorda quando a bandeja do sistema fala com ele) |
| Vezes que acorda parado | 0 (medido no ícone rodando, por 3 minutos, 0 trocas de contexto e 0 ns de CPU) |

O ícone também não custa nada pro painel. Ele sempre se apresenta como *Active* (o Plasma só faz pulsar ícones que pedem atenção), é um SVG simples sem animação, e o painel só é avisado pra redesenhar quando o nível muda de verdade.

A parte root (`maxeco-helper`) só roda por uma fração de segundo na hora de trocar de nível (uns 0,2 s no PC acima).

## Requisitos

Linux x86_64 com systemd, polkit 0.106 ou mais novo (a versão que lê regras em JavaScript), glibc 2.34 ou mais nova, e uma bandeja que fale StatusNotifierItem. O KDE Plasma já vem pronto, o GNOME precisa da extensão *AppIndicator and KStatusNotifierItem Support*, e a maioria dos outros painéis funciona. Em outras arquiteturas compile da fonte com `make LIBC=1` (mesmo programa, ligado à biblioteca C, cerca de 1,8 MB de RSS por causa da biblioteca compartilhada).

A janela de atualização é um programinha em Qt 6 que só roda durante a atualização (Qt 6 Widgets, que o KDE Plasma já tem). Sem Qt 6 o atualizador usa notificações.

## Instalar

```sh
curl -fsSL https://raw.githubusercontent.com/Kxinha/MaxEco/main/install.sh | bash
```

O instalador pega o pacote da sua distro no canal de atualizações, só instala se o sha256 bater com o `SHA256SUMS` do canal, e usa o gerenciador de pacotes da própria distro (pacman, apt, dnf, zypper ou rpm-ostree). Ele pede a senha uma vez, pelo sudo no terminal ou pela janela de senha do desktop, e depois abre o ícone na bandeja. Rodar de novo atualiza o MaxEco e mantém o nível que estava ligado.

As opções vão do lado do bash, por exemplo `curl -fsSL .../install.sh | MAXECO_MIRROR=gitlab bash`:

| Opção | O que faz |
|---|---|
| `MAXECO_MIRROR=gitlab` | baixa do [espelho no GitLab](https://gitlab.com/kxinha/MaxEco) em vez do GitHub |
| `MAXECO_VERSION=1.2.0` | instala essa release em vez da última |
| `MAXECO_FORMAT=deb` | força o tipo de pacote (`arch`, `deb` ou `rpm`) |
| `MAXECO_NO_START=1` | não abre o ícone na bandeja no final |

Ou baixe o pacote você mesmo em [canal de atualizações](https://github.com/Kxinha/MaxEco/tree/main/packages):

| Distro | Arquivo | Instalar | Remover |
|---|---|---|---|
| Arch, CachyOS, Manjaro, EndeavourOS | `maxeco-1.5.4-1-x86_64.pkg.tar.zst` | `sudo pacman -U ./maxeco-1.5.4-1-x86_64.pkg.tar.zst` | `sudo pacman -R maxeco` |
| Debian, Ubuntu, Mint, Pop!_OS | `maxeco_1.5.4-1_amd64.deb` | `sudo apt install ./maxeco_1.5.4-1_amd64.deb` | `sudo apt remove maxeco` |
| Fedora, Nobara | `maxeco-1.5.4-1.x86_64.rpm` | `sudo dnf install ./maxeco-1.5.4-1.x86_64.rpm` | `sudo dnf remove maxeco` |
| openSUSE | `maxeco-1.5.4-1.x86_64.rpm` | `sudo zypper install --allow-unsigned-rpm ./maxeco-1.5.4-1.x86_64.rpm` | `sudo zypper remove maxeco` |
| Bazzite, Silverblue, Kinoite | `maxeco-1.5.4-1.x86_64.rpm` | `rpm-ostree install ./maxeco-1.5.4-1.x86_64.rpm` e reiniciar | `rpm-ostree uninstall maxeco` |

O `SHA256SUMS` do mesmo canal tem o checksum de cada arquivo. Remover o pacote volta pro 0 % antes.

Da fonte (qualquer distro, é também como os pacotes são feitos):

```sh
make
sudo make install PREFIX=/usr
sudo systemctl daemon-reload
```

O `packaging/build.sh` gera o tarball da fonte, os três pacotes e o `SHA256SUMS` em `dist/`, sem root e em qualquer distro (o `.deb` precisa do `dpkg-deb`, o `.rpm` precisa do `rpmbuild`).

Depois abra o **MaxEco** pelo menu de aplicativos.

## Como funciona

```
bandeja (maxeco, usuário)
  1 a 100 %  systemctl start maxeco-level@N.service   puxa antes o maxeco.service
                                                        ExecStart = maxeco-helper prepare
  0 %        systemctl stop maxeco.service              ExecStop  = maxeco-helper off

maxeco-level@N.service (root, oneshot)
  ExecStart = maxeco-helper level N
```

O `/usr/share/polkit-1/rules.d/50-maxeco.rules` deixa quem está sentado na máquina iniciar do `maxeco-level@1.service` ao `maxeco-level@100.service` e os perfis personalizados acima, além de iniciar e parar o `maxeco.service`, e nada além disso, sem senha. O menu usa passos de 10 %, mas qualquer porcentagem inteira funciona na mão, por exemplo `systemctl start maxeco-level@35.service`. O helper guarda o nível atual em `/run/maxeco/level`, e o `maxeco-resume.service` reaplica esse nível depois de uma suspensão, porque os drivers de vídeo esquecem as travas de clock enquanto a placa fica desligada.

O MaxEco só pausa o `pc-panel-fand.service` quando consegue aplicar uma curva às ventoinhas da placa-mãe. Os níveis globais incluem as ventoinhas. Nos perfis personalizados, o último campo seleciona esse controle. Ao desativá-lo, mesmo com limites de CPU ou GPU em uso, o MaxEco restaura os ajustes do chip e só inicia o PC Panel se ele estava rodando antes. Na retomada, ele verifica o controlador de novo e mantém o estado original. A configuração de inicialização permanece igual.

A [integração opcional com o max-desempenho](contrib/max-desempenho/) também restaura os clocks da GPU sem sobrescrever o controle das ventoinhas. Se você instalou os arquivos antigos manualmente, substitua os dois drop-ins e a unidade de restauração juntos e aplique o patch incluído à versão correspondente do script local. Os pacotes preservam esses arquivos locais.

## Testes

```sh
make build/t_controls && QT_QPA_PLATFORM=offscreen build/t_controls
git show v1.4.0:data/update.sh > build/previous-update.sh && tests/t_upgrade.sh build/previous-update.sh
tests/t_helper.sh                                          # helper contra um sysfs falso (processador, vídeo, chips de fan), em vários níveis
dbus-run-session -- python3 -I tests/t_tray.py build/maxeco  # bandeja num barramento privado, com bandeja, systemctl e kscreen-doctor falsos
tests/t_install.sh                                         # install.sh com curl, sudo e gerenciadores de pacote falsos, depois do packaging/build.sh
tests/t_update.sh                                          # o atualizador e sua janela Qt fora da tela, com curl, pacman e pkexec falsos
```

Nenhum deles mexe na máquina de verdade.

## Licença

MIT
