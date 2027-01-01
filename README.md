# Interrupções de energia no Rio de Janeiro

![C++17](https://img.shields.io/badge/C%2B%2B-17-ff6f52?style=flat-square&logo=cplusplus&logoColor=white)
![Dados: ANEEL](https://img.shields.io/badge/dados-ANEEL-14444e?style=flat-square)
![Período: jan a out de 2026](https://img.shields.io/badge/per%C3%ADodo-jan%20a%20out%202026-14444e?style=flat-square)
![Status: em desenvolvimento](https://img.shields.io/badge/status-em%20desenvolvimento-dc6049?style=flat-square)

Quando falta luz no Rio de Janeiro, quanto disso coincide com vento forte? Para responder, este projeto trata os registros oficiais de interrupção de energia e cruza cada município com o vento medido no aeroporto mais próximo.

A etapa atual é o **tratamento dos dados, escrito em C++17**.

## Como o tratamento funciona

```mermaid
flowchart LR
    A["<b>Base nacional</b><br/>CSV da ANEEL<br/>8.802.960 linhas"] --> B["<b>Leitura paralela</b><br/>um bloco do arquivo<br/>por thread"]
    B --> C["<b>Filtro</b><br/>Rio de Janeiro<br/>744.467 registros"]
    C --> D["<b>Tratamento</b><br/>duração, causa<br/>e município"]
    D --> E["<b>Cruzamento</b><br/>vento do aeroporto<br/>mais próximo"]
    D --> F[("Base tratada<br/>CSV")]
    E --> G[("Indicadores<br/>JSON")]
    classDef etapa fill:#14444e,stroke:#dc6049,stroke-width:2px,color:#ffffff
    classDef saida fill:#dc6049,stroke:#dc6049,color:#ffffff
    class A,B,C,D,E etapa
    class F,G saida
```

O programa processa o arquivo nacional de 3,4 GB em **1,28 s** com duas threads. Uma versão equivalente em Python, feita só para comparação, levou 21,7 s na mesma máquina e chegou aos mesmos resultados.

## O que os dados mostram até agora

```mermaid
%%{init: {"theme": "base", "themeVariables": {"xyChart": {"plotColorPalette": "#dc6049", "backgroundColor": "transparent", "titleColor": "#8b949e", "xAxisLabelColor": "#8b949e", "xAxisTitleColor": "#8b949e", "xAxisTickColor": "#8b949e", "xAxisLineColor": "#8b949e", "yAxisLabelColor": "#8b949e", "yAxisTitleColor": "#8b949e", "yAxisTickColor": "#8b949e", "yAxisLineColor": "#8b949e"}}}}%%
xychart-beta
    title "Unidades afetadas por mês em 2026, em milhões"
    x-axis ["jan", "fev", "mar", "abr*", "mai", "jun", "jul", "ago", "set", "out"]
    y-axis "milhões" 0 --> 9
    bar [7.22, 8.3, 3.51, 1.6, 2.47, 3.04, 6.58, 4.32, 5.31, 4.72]
```

\* A Light não tem registros de abril na base. Em julho, um único dia de vendaval, o dia 29, somou 3,2 milhões: 6,9% do total do período.

```mermaid
%%{init: {"theme": "base", "themeVariables": {"xyChart": {"plotColorPalette": "#dc6049", "backgroundColor": "transparent", "titleColor": "#8b949e", "xAxisLabelColor": "#8b949e", "xAxisTitleColor": "#8b949e", "xAxisTickColor": "#8b949e", "xAxisLineColor": "#8b949e", "yAxisLabelColor": "#8b949e", "yAxisTitleColor": "#8b949e", "yAxisTickColor": "#8b949e", "yAxisLineColor": "#8b949e"}}}}%%
xychart-beta horizontal
    title "Causas registradas, % das unidades afetadas"
    x-axis ["Falha de equipamento", "Falha não identificada", "Árvore ou vegetação", "Meio ambiente, sem detalhe", "Vento", "Não classificada", "Descarga atmosférica", "Outras"]
    y-axis "%" 0 --> 35
    bar [33.5, 17.8, 16.3, 9.2, 7.8, 4.1, 3.4, 7.9]
```

```mermaid
%%{init: {"theme": "base", "themeVariables": {"xyChart": {"plotColorPalette": "#dc6049", "backgroundColor": "transparent", "titleColor": "#8b949e", "xAxisLabelColor": "#8b949e", "xAxisTitleColor": "#8b949e", "xAxisTickColor": "#8b949e", "xAxisLineColor": "#8b949e", "yAxisLabelColor": "#8b949e", "yAxisTitleColor": "#8b949e", "yAxisTickColor": "#8b949e", "yAxisLineColor": "#8b949e"}}}}%%
xychart-beta horizontal
    title "Municípios com mais unidades afetadas, em milhões"
    x-axis ["Rio de Janeiro", "São Gonçalo", "Duque de Caxias", "Angra dos Reis", "Cabo Frio", "Niterói", "Nova Iguaçu", "Maricá", "Petrópolis", "Araruama"]
    y-axis "milhões" 0 --> 11
    bar [10.5, 2.4, 1.8, 1.6, 1.5, 1.5, 1.4, 1.3, 1.3, 1.2]
```

> [!NOTE]
> "Unidades afetadas" soma todas as interrupções não programadas. A mesma residência ou comércio conta mais de uma vez se ficou sem energia em mais de uma ocorrência.

## O que há no repositório

| Arquivo | Conteúdo |
|---|---|
| [`src/main.cpp`](src/main.cpp) | Tratamento em C++ |
| [`dados_tratados/amostra_interrupcoes_rj_2026.csv`](dados_tratados/amostra_interrupcoes_rj_2026.csv) | 1.000 registros sorteados da base tratada |
| [`dados_tratados/indicadores_municipios_2026.json`](dados_tratados/indicadores_municipios_2026.json) | Séries diárias dos 92 municípios |
| `third_party/nlohmann/json.hpp` | Biblioteca para gravar JSON |

A base completa, com 744.467 registros, tem 105 MB e passa do limite de arquivo do GitHub. Ela será publicada em [Releases](../../releases). A [amostra](dados_tratados/amostra_interrupcoes_rj_2026.csv) tem as mesmas colunas e pode ser vista direto na página.

<details>
<summary><b>Colunas da base tratada</b></summary>

| Coluna | Conteúdo |
|---|---|
| `municipio_ibge`, `municipio` | Código IBGE e nome |
| `distribuidora` | Empresa responsável |
| `inicio`, `fim`, `duracao_min` | Horários e duração em minutos |
| `tipo` | `programada` ou `nao_programada` |
| `causa`, `detalhe` | Classificação informada pela distribuidora |
| `causa_natural` | 1 para vento, árvore, descarga atmosférica e meio ambiente |
| `unidades_afetadas` | Unidades consumidoras atingidas |

</details>

<details>
<summary><b>Decisões técnicas</b></summary>

- **Leitura paralela sem mutex.** Cada thread lê um bloco do arquivo e soma no próprio resultado. A junção acontece no fim.
- **Nenhuma linha perdida entre blocos.** Uma linha pertence ao bloco em que começa. O resultado é igual com 1, 2 e 5 threads.
- **Ausência não é zero.** A Light não tem registros de abril de 2026 na base. Esses dias ficam como nulos e fora das médias.
- **Menos cópias.** Os campos do CSV são separados com `std::string_view`.

</details>

## Compilar

```bash
g++ -std=c++17 -O2 -Ithird_party src/main.cpp -o aneel_etl -lpthread
```

A execução também depende de arquivos de apoio (vento, chuva e municípios) que ainda não estão no repositório.

## Andamento

- [x] Leitura da base nacional em paralelo
- [x] Filtro e limpeza dos registros do Rio de Janeiro
- [x] Cruzamento com o vento dos aeroportos
- [x] Indicadores por município
- [ ] Arquivos de apoio para reproduzir o processamento
- [ ] Análise do efeito do vento e da chuva
- [ ] Visualização dos resultados

## Fontes

[ANEEL, interrupções de energia](https://dadosabertos.aneel.gov.br/dataset/interrupcoes-de-energia-eletrica-nas-redes-de-distribuicao) · [METAR, Iowa Environmental Mesonet](https://mesonet.agron.iastate.edu/request/download.phtml?network=BR__ASOS) · [NASA POWER](https://power.larc.nasa.gov/) · [IBGE](https://servicodados.ibge.gov.br/api/docs/malhas)

---

Desenvolvido por **Matheus Barbosa Almeida**, estudante de Análise e Desenvolvimento de Sistemas.
