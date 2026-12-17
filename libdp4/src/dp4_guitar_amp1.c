#include "dp4_guitar_amp1.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_guitar_amp1_pass.h"
#include "dp4_process.h"
#include "dp4_tail_slots.h"

/* The rest state the OS leaves on the unit, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr[] = {
    {0x01u, 0x010000}, {0x02u, 0x000400}, {0x03u, 0x7c6aaa}, {0x04u, 0x05a0f0}, {0x05u, 0x00a3d7},
    {0x06u, 0x800001}, {0x07u, 0x008000}, {0x08u, 0x000100}, {0x09u, 0xffff00}, {0x0au, 0x180000},
    {0x0bu, 0x1c0000}, {0x8cu, 0x7f5c29}, {0x8du, 0x7fef9d}, {0xbfu, 0x7fffff},
};

/* The delay line's non-zero words at rest. */
static const struct {
  uint16_t address;
  int16_t word;
} k_rest_delay[] = {
    {15614u, -32767}, {15615u, -32767}, {15616u, -32767}, {15617u, -32767}, {15618u, -32766},
    {15619u, -32766}, {15620u, -32765}, {15621u, -32764}, {15622u, -32763}, {15623u, -32762},
    {15624u, -32760}, {15625u, -32759}, {15626u, -32757}, {15627u, -32755}, {15628u, -32753},
    {15629u, -32751}, {15630u, -32749}, {15631u, -32747}, {15632u, -32744}, {15633u, -32742},
    {15634u, -32739}, {15635u, -32736}, {15636u, -32733}, {15637u, -32730}, {15638u, -32726},
    {15639u, -32723}, {15640u, -32719}, {15641u, -32715}, {15642u, -32711}, {15643u, -32707},
    {15644u, -32703}, {15645u, -32698}, {15646u, -32694}, {15647u, -32689}, {15648u, -32684},
    {15649u, -32679}, {15650u, -32674}, {15651u, -32669}, {15652u, -32663}, {15653u, -32658},
    {15654u, -32652}, {15655u, -32646}, {15656u, -32640}, {15657u, -32634}, {15658u, -32627},
    {15659u, -32621}, {15660u, -32614}, {15661u, -32607}, {15662u, -32600}, {15663u, -32593},
    {15664u, -32586}, {15665u, -32578}, {15666u, -32571}, {15667u, -32563}, {15668u, -32555},
    {15669u, -32547}, {15670u, -32539}, {15671u, -32530}, {15672u, -32522}, {15673u, -32513},
    {15674u, -32504}, {15675u, -32495}, {15676u, -32486}, {15677u, -32476}, {15678u, -32467},
    {15679u, -32457}, {15680u, -32447}, {15681u, -32437}, {15682u, -32427}, {15683u, -32416},
    {15684u, -32406}, {15685u, -32395}, {15686u, -32384}, {15687u, -32373}, {15688u, -32362},
    {15689u, -32350}, {15690u, -32338}, {15691u, -32327}, {15692u, -32315}, {15693u, -32302},
    {15694u, -32290}, {15695u, -32277}, {15696u, -32265}, {15697u, -32252}, {15698u, -32239},
    {15699u, -32225}, {15700u, -32212}, {15701u, -32198}, {15702u, -32184}, {15703u, -32170},
    {15704u, -32156}, {15705u, -32141}, {15706u, -32127}, {15707u, -32112}, {15708u, -32097},
    {15709u, -32081}, {15710u, -32066}, {15711u, -32050}, {15712u, -32034}, {15713u, -32018},
    {15714u, -32002}, {15715u, -31985}, {15716u, -31968}, {15717u, -31951}, {15718u, -31934},
    {15719u, -31916}, {15720u, -31899}, {15721u, -31881}, {15722u, -31863}, {15723u, -31844},
    {15724u, -31826}, {15725u, -31807}, {15726u, -31788}, {15727u, -31769}, {15728u, -31749},
    {15729u, -31729}, {15730u, -31709}, {15731u, -31689}, {15732u, -31668}, {15733u, -31647},
    {15734u, -31626}, {15735u, -31605}, {15736u, -31583}, {15737u, -31562}, {15738u, -31539},
    {15739u, -31517}, {15740u, -31494}, {15741u, -31471}, {15742u, -31448}, {15743u, -31425},
    {15744u, -31401}, {15745u, -31377}, {15746u, -31352}, {15747u, -31327}, {15748u, -31302},
    {15749u, -31277}, {15750u, -31251}, {15751u, -31225}, {15752u, -31199}, {15753u, -31173},
    {15754u, -31146}, {15755u, -31118}, {15756u, -31091}, {15757u, -31063}, {15758u, -31034},
    {15759u, -31006}, {15760u, -30977}, {15761u, -30947}, {15762u, -30917}, {15763u, -30887},
    {15764u, -30857}, {15765u, -30826}, {15766u, -30795}, {15767u, -30763}, {15768u, -30731},
    {15769u, -30698}, {15770u, -30665}, {15771u, -30632}, {15772u, -30598}, {15773u, -30564},
    {15774u, -30529}, {15775u, -30494}, {15776u, -30458}, {15777u, -30422}, {15778u, -30385},
    {15779u, -30348}, {15780u, -30311}, {15781u, -30273}, {15782u, -30234}, {15783u, -30195},
    {15784u, -30155}, {15785u, -30115}, {15786u, -30074}, {15787u, -30033}, {15788u, -29991},
    {15789u, -29948}, {15790u, -29905}, {15791u, -29861}, {15792u, -29817}, {15793u, -29771},
    {15794u, -29726}, {15795u, -29679}, {15796u, -29632}, {15797u, -29584}, {15798u, -29535},
    {15799u, -29486}, {15800u, -29436}, {15801u, -29385}, {15802u, -29333}, {15803u, -29281},
    {15804u, -29227}, {15805u, -29173}, {15806u, -29117}, {15807u, -29061}, {15808u, -29004},
    {15809u, -28946}, {15810u, -28887}, {15811u, -28827}, {15812u, -28765}, {15813u, -28703},
    {15814u, -28640}, {15815u, -28575}, {15816u, -28509}, {15817u, -28442}, {15818u, -28373},
    {15819u, -28304}, {15820u, -28232}, {15821u, -28160}, {15822u, -28085}, {15823u, -28010},
    {15824u, -27932}, {15825u, -27853}, {15826u, -27773}, {15827u, -27690}, {15828u, -27605},
    {15829u, -27519}, {15830u, -27430}, {15831u, -27340}, {15832u, -27247}, {15833u, -27151},
    {15834u, -27053}, {15835u, -26953}, {15836u, -26849}, {15837u, -26743}, {15838u, -26634},
    {15839u, -26521}, {15840u, -26405}, {15841u, -26285}, {15842u, -26161}, {15843u, -26033},
    {15844u, -25901}, {15845u, -25764}, {15846u, -25622}, {15847u, -25474}, {15848u, -25320},
    {15849u, -25159}, {15850u, -24992}, {15851u, -24817}, {15852u, -24633}, {15853u, -24440},
    {15854u, -24236}, {15855u, -24020}, {15856u, -23792}, {15857u, -23548}, {15858u, -23287},
    {15859u, -23006}, {15860u, -22701}, {15861u, -22368}, {15862u, -22001}, {15863u, -21592},
    {15864u, -21127}, {15865u, -20590}, {15866u, -19949}, {15867u, -19152}, {15868u, -18079},
    {15869u, -16379}, {15871u, 16379},  {15872u, 18079},  {15873u, 19152},  {15874u, 19949},
    {15875u, 20590},  {15876u, 21127},  {15877u, 21592},  {15878u, 22001},  {15879u, 22368},
    {15880u, 22701},  {15881u, 23006},  {15882u, 23287},  {15883u, 23548},  {15884u, 23792},
    {15885u, 24020},  {15886u, 24236},  {15887u, 24440},  {15888u, 24633},  {15889u, 24817},
    {15890u, 24992},  {15891u, 25159},  {15892u, 25320},  {15893u, 25474},  {15894u, 25622},
    {15895u, 25764},  {15896u, 25901},  {15897u, 26033},  {15898u, 26161},  {15899u, 26285},
    {15900u, 26405},  {15901u, 26521},  {15902u, 26634},  {15903u, 26743},  {15904u, 26849},
    {15905u, 26953},  {15906u, 27053},  {15907u, 27151},  {15908u, 27247},  {15909u, 27340},
    {15910u, 27430},  {15911u, 27519},  {15912u, 27605},  {15913u, 27690},  {15914u, 27773},
    {15915u, 27853},  {15916u, 27932},  {15917u, 28010},  {15918u, 28085},  {15919u, 28160},
    {15920u, 28232},  {15921u, 28304},  {15922u, 28373},  {15923u, 28442},  {15924u, 28509},
    {15925u, 28575},  {15926u, 28640},  {15927u, 28703},  {15928u, 28765},  {15929u, 28827},
    {15930u, 28887},  {15931u, 28946},  {15932u, 29004},  {15933u, 29061},  {15934u, 29117},
    {15935u, 29173},  {15936u, 29227},  {15937u, 29281},  {15938u, 29333},  {15939u, 29385},
    {15940u, 29436},  {15941u, 29486},  {15942u, 29535},  {15943u, 29584},  {15944u, 29632},
    {15945u, 29679},  {15946u, 29726},  {15947u, 29771},  {15948u, 29817},  {15949u, 29861},
    {15950u, 29905},  {15951u, 29948},  {15952u, 29991},  {15953u, 30033},  {15954u, 30074},
    {15955u, 30115},  {15956u, 30155},  {15957u, 30195},  {15958u, 30234},  {15959u, 30273},
    {15960u, 30311},  {15961u, 30348},  {15962u, 30385},  {15963u, 30422},  {15964u, 30458},
    {15965u, 30494},  {15966u, 30529},  {15967u, 30564},  {15968u, 30598},  {15969u, 30632},
    {15970u, 30665},  {15971u, 30698},  {15972u, 30731},  {15973u, 30763},  {15974u, 30795},
    {15975u, 30826},  {15976u, 30857},  {15977u, 30887},  {15978u, 30917},  {15979u, 30947},
    {15980u, 30977},  {15981u, 31006},  {15982u, 31034},  {15983u, 31063},  {15984u, 31091},
    {15985u, 31118},  {15986u, 31146},  {15987u, 31173},  {15988u, 31199},  {15989u, 31225},
    {15990u, 31251},  {15991u, 31277},  {15992u, 31302},  {15993u, 31327},  {15994u, 31352},
    {15995u, 31377},  {15996u, 31401},  {15997u, 31425},  {15998u, 31448},  {15999u, 31471},
    {16000u, 31494},  {16001u, 31517},  {16002u, 31539},  {16003u, 31562},  {16004u, 31583},
    {16005u, 31605},  {16006u, 31626},  {16007u, 31647},  {16008u, 31668},  {16009u, 31689},
    {16010u, 31709},  {16011u, 31729},  {16012u, 31749},  {16013u, 31769},  {16014u, 31788},
    {16015u, 31807},  {16016u, 31826},  {16017u, 31844},  {16018u, 31863},  {16019u, 31881},
    {16020u, 31899},  {16021u, 31916},  {16022u, 31934},  {16023u, 31951},  {16024u, 31968},
    {16025u, 31985},  {16026u, 32002},  {16027u, 32018},  {16028u, 32034},  {16029u, 32050},
    {16030u, 32066},  {16031u, 32081},  {16032u, 32097},  {16033u, 32112},  {16034u, 32127},
    {16035u, 32141},  {16036u, 32156},  {16037u, 32170},  {16038u, 32184},  {16039u, 32198},
    {16040u, 32212},  {16041u, 32225},  {16042u, 32239},  {16043u, 32252},  {16044u, 32265},
    {16045u, 32277},  {16046u, 32290},  {16047u, 32302},  {16048u, 32315},  {16049u, 32327},
    {16050u, 32338},  {16051u, 32350},  {16052u, 32362},  {16053u, 32373},  {16054u, 32384},
    {16055u, 32395},  {16056u, 32406},  {16057u, 32416},  {16058u, 32427},  {16059u, 32437},
    {16060u, 32447},  {16061u, 32457},  {16062u, 32467},  {16063u, 32476},  {16064u, 32486},
    {16065u, 32495},  {16066u, 32504},  {16067u, 32513},  {16068u, 32522},  {16069u, 32530},
    {16070u, 32539},  {16071u, 32547},  {16072u, 32555},  {16073u, 32563},  {16074u, 32571},
    {16075u, 32578},  {16076u, 32586},  {16077u, 32593},  {16078u, 32600},  {16079u, 32607},
    {16080u, 32614},  {16081u, 32621},  {16082u, 32627},  {16083u, 32634},  {16084u, 32640},
    {16085u, 32646},  {16086u, 32652},  {16087u, 32658},  {16088u, 32663},  {16089u, 32669},
    {16090u, 32674},  {16091u, 32679},  {16092u, 32684},  {16093u, 32689},  {16094u, 32694},
    {16095u, 32698},  {16096u, 32703},  {16097u, 32707},  {16098u, 32711},  {16099u, 32715},
    {16100u, 32719},  {16101u, 32723},  {16102u, 32726},  {16103u, 32730},  {16104u, 32733},
    {16105u, 32736},  {16106u, 32739},  {16107u, 32742},  {16108u, 32744},  {16109u, 32747},
    {16110u, 32749},  {16111u, 32751},  {16112u, 32753},  {16113u, 32755},  {16114u, 32757},
    {16115u, 32759},  {16116u, 32760},  {16117u, 32762},  {16118u, 32763},  {16119u, 32764},
    {16120u, 32765},  {16121u, 32766},  {16122u, 32766},  {16123u, 32767},  {16124u, 32767},
    {16125u, 32767},  {16126u, 32767},  {16127u, 32767},
};

/* One device frame: the words the config owns, the algorithm's own slots and, where the loader
 * installs one, the serial-I/O tail window that follows them. */
static void dp4_guitar_amp1_run(dp4_guitar_amp1_state *state,
                                const dp4_guitar_amp1_config *config) {
  dp4_guitar_amp1_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0x70] = config->amp_preamp_gain_db;
  esp->gpr[0x71] = config->amp_output_level;
  esp->gpr[0x97] = config->amp_tube_bias;
  esp->gpr[0x69] = config->pre_eq_input_level_trim_db;
  esp->gpr[0x9c] = config->pre_eq_high_pass_cutoff_hz;
  esp->gpr[0x5b] = config->pre_eq_fc;
  esp->gpr[0x5c] = config->pre_eq_fc_5c;
  esp->gpr[0x59] = config->hz_gain;
  esp->gpr[0x5a] = config->hz_gain_5a;
  esp->gpr[0x5d] = config->db_q;
  esp->gpr[0x5e] = config->db_q_5e;
  esp->gpr[0x8e] = config->noise_gate_off_belowd_b;
  esp->gpr[0x8f] = config->noise_gate_on_aboved_b;
  esp->gpr[0xb0] = config->gate_release_time;
  esp->gpr[0x9d] = config->speaker_high_pass_cutoff_hz;
  esp->gpr[0x61] = config->out_eq1_fc;
  esp->gpr[0x62] = config->out_eq1_fc_62;
  esp->gpr[0x5f] = config->hz_gain_2;
  esp->gpr[0x60] = config->hz_gain_2_60;
  esp->gpr[0x63] = config->db_q_2;
  esp->gpr[0x64] = config->db_q_2_64;
  esp->gpr[0xa8] = config->out_eq2_fc;
  esp->gpr[0xa9] = config->out_eq2_fc_a9;
  esp->gpr[0xa6] = config->hz_gain_3;
  esp->gpr[0xa7] = config->hz_gain_3_a7;
  esp->gpr[0xaa] = config->db_q_3;
  esp->gpr[0xab] = config->db_q_3_ab;
  esp->gpr[0xa0] = config->speaker_low_pass_cutoff_khz_a0;
  esp->gpr[0xa1] = config->speaker_low_pass_cutoff_khz_a1;
  esp->gpr[0xa2] = config->speaker_low_pass_cutoff_khz_a2;
  esp->gpr[0xa3] = config->speaker_low_pass_cutoff_khz_a3;
  esp->gpr[0xa4] = config->speaker_low_pass_cutoff_khz_a4;
  esp->gpr[0xa5] = config->speaker_low_pass_cutoff_khz_a5;
  esp->gpr[0xb6] = config->speaker_low_pass_cutoff_khz_b6;
  esp->gpr[0xb7] = config->speaker_low_pass_cutoff_khz_b7;

  dp4_guitar_amp1_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_guitar_amp1_frame(dp4_guitar_amp1_state *state,
                                  const dp4_guitar_amp1_config *config,
                                  const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_guitar_amp1_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_guitar_amp1_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_guitar_amp1_state_init(dp4_guitar_amp1_state *state,
                                const dp4_guitar_amp1_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0x70] = config->amp_preamp_gain_db;
  state->esp.gpr[0x71] = config->amp_output_level;
  state->esp.gpr[0x97] = config->amp_tube_bias;
  state->esp.gpr[0x69] = config->pre_eq_input_level_trim_db;
  state->esp.gpr[0x9c] = config->pre_eq_high_pass_cutoff_hz;
  state->esp.gpr[0x5b] = config->pre_eq_fc;
  state->esp.gpr[0x5c] = config->pre_eq_fc_5c;
  state->esp.gpr[0x59] = config->hz_gain;
  state->esp.gpr[0x5a] = config->hz_gain_5a;
  state->esp.gpr[0x5d] = config->db_q;
  state->esp.gpr[0x5e] = config->db_q_5e;
  state->esp.gpr[0x8e] = config->noise_gate_off_belowd_b;
  state->esp.gpr[0x8f] = config->noise_gate_on_aboved_b;
  state->esp.gpr[0xb0] = config->gate_release_time;
  state->esp.gpr[0x9d] = config->speaker_high_pass_cutoff_hz;
  state->esp.gpr[0x61] = config->out_eq1_fc;
  state->esp.gpr[0x62] = config->out_eq1_fc_62;
  state->esp.gpr[0x5f] = config->hz_gain_2;
  state->esp.gpr[0x60] = config->hz_gain_2_60;
  state->esp.gpr[0x63] = config->db_q_2;
  state->esp.gpr[0x64] = config->db_q_2_64;
  state->esp.gpr[0xa8] = config->out_eq2_fc;
  state->esp.gpr[0xa9] = config->out_eq2_fc_a9;
  state->esp.gpr[0xa6] = config->hz_gain_3;
  state->esp.gpr[0xa7] = config->hz_gain_3_a7;
  state->esp.gpr[0xaa] = config->db_q_3;
  state->esp.gpr[0xab] = config->db_q_3_ab;
  state->esp.gpr[0xa0] = config->speaker_low_pass_cutoff_khz_a0;
  state->esp.gpr[0xa1] = config->speaker_low_pass_cutoff_khz_a1;
  state->esp.gpr[0xa2] = config->speaker_low_pass_cutoff_khz_a2;
  state->esp.gpr[0xa3] = config->speaker_low_pass_cutoff_khz_a3;
  state->esp.gpr[0xa4] = config->speaker_low_pass_cutoff_khz_a4;
  state->esp.gpr[0xa5] = config->speaker_low_pass_cutoff_khz_a5;
  state->esp.gpr[0xb6] = config->speaker_low_pass_cutoff_khz_b6;
  state->esp.gpr[0xb7] = config->speaker_low_pass_cutoff_khz_b7;

  state->esp.dlength = 0x3cfdffu;
  state->esp.abase = 0x3cfe0fu;
  state->esp.bbase = 0x3cfe0fu;
  state->esp.dbase = 0xffff00u;
  state->esp.sigreg = 0xffffffu;
  state->esp.memsiz = 0x0000ffu;

  for (unsigned index = 0; index < sizeof k_rest_delay / sizeof k_rest_delay[0]; index++) {
    state->delay[k_rest_delay[index].address] = k_rest_delay[index].word;
  }
}

DP4_PROCESS_DEFINE(guitar_amp1, dp4_guitar_amp1_frame)
