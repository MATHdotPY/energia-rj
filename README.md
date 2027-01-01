![Interrupções de energia no Rio de Janeiro](docs/img/banner.svg)

![C++17](https://img.shields.io/badge/C%2B%2B-17-ff6f52?style=flat-square&logo=cplusplus&logoColor=white)
![Dados: ANEEL](https://img.shields.io/badge/dados-ANEEL-14444e?style=flat-square)
![Período: jan a out de 2026](https://img.shields.io/badge/per%C3%ADodo-jan%20a%20out%202026-14444e?style=flat-square)
![Status: em desenvolvimento](https://img.shields.io/badge/status-em%20desenvolvimento-dc6049?style=flat-square)

Quando falta luz no Rio de Janeiro, quanto disso coincide com vento forte? Para responder, este projeto trata os registros oficiais de interrupção de energia e cruza cada município com o vento medido no aeroporto mais próximo.

A etapa atual é o **tratamento dos dados, escrito em C++17**.

## Como o tratamento funciona

![Etapas: base nacional, leitura paralela, filtro, tratamento, cruzamento e saída](docs/img/fluxo.svg)

![De 8,8 milhões de linhas do país a 729 mil interrupções não programadas no estado](docs/img/funil.svg)

O programa processa o arquivo nacional de 3,4 GB em **1,28 s** com duas threads. Uma versão equivalente em Python, feita só para comparação, levou 21,7 s na mesma máquina e chegou aos mesmos resultados.

## O que os dados mostram até agora

![Unidades afetadas por dia no estado em 2026](docs/img/serie_diaria.svg)

![Causas registradas pelas distribuidoras](docs/img/causas.svg)

![Dez municípios com mais unidades afetadas](docs/img/municipios.svg)

> [!NOTE]
> "Unidades afetadas" soma todas as interrupções não programadas. A mesma residência ou comércio conta mais de uma vez se ficou sem energia em mais de uma ocorrência.

## O que há no repositório

```
├── src/main.cpp                              tratamento em C++
├── third_party/nlohmann/json.hpp             biblioteca para gravar JSON
├── dados_tratados/
│   ├── amostra_interrupcoes_rj_2026.csv      1.000 registros sorteados da base tratada
│   └── indicadores_municipios_2026.json      séries diárias dos 92 municípios
└── docs/img/                                 imagens deste README
```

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
