#include "dp4_guitar_amp2.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_guitar_amp2_pass.h"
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
    {15614u, -32767}, {15615u, -32767}, {15616u, -32766}, {15617u, -32765}, {15618u, -32763},
    {15619u, -32761}, {15620u, -32758}, {15621u, -32755}, {15622u, -32751}, {15623u, -32747},
    {15624u, -32742}, {15625u, -32737}, {15626u, -32731}, {15627u, -32725}, {15628u, -32718},
    {15629u, -32711}, {15630u, -32703}, {15631u, -32695}, {15632u, -32686}, {15633u, -32677},
    {15634u, -32667}, {15635u, -32657}, {15636u, -32646}, {15637u, -32635}, {15638u, -32623},
    {15639u, -32611}, {15640u, -32598}, {15641u, -32585}, {15642u, -32571}, {15643u, -32557},
    {15644u, -32542}, {15645u, -32526}, {15646u, -32510}, {15647u, -32494}, {15648u, -32477},
    {15649u, -32460}, {15650u, -32442}, {15651u, -32423}, {15652u, -32404}, {15653u, -32385},
    {15654u, -32365}, {15655u, -32345}, {15656u, -32323}, {15657u, -32302}, {15658u, -32280},
    {15659u, -32257}, {15660u, -32234}, {15661u, -32211}, {15662u, -32186}, {15663u, -32162},
    {15664u, -32136}, {15665u, -32111}, {15666u, -32084}, {15667u, -32058}, {15668u, -32030},
    {15669u, -32002}, {15670u, -31974}, {15671u, -31945}, {15672u, -31915}, {15673u, -31885},
    {15674u, -31855}, {15675u, -31824}, {15676u, -31792}, {15677u, -31760}, {15678u, -31727},
    {15679u, -31694}, {15680u, -31660}, {15681u, -31625}, {15682u, -31590}, {15683u, -31555},
    {15684u, -31519}, {15685u, -31482}, {15686u, -31445}, {15687u, -31407}, {15688u, -31369},
    {15689u, -31330}, {15690u, -31290}, {15691u, -31250}, {15692u, -31209}, {15693u, -31168},
    {15694u, -31126}, {15695u, -31084}, {15696u, -31041}, {15697u, -30997}, {15698u, -30953},
    {15699u, -30909}, {15700u, -30863}, {15701u, -30817}, {15702u, -30771}, {15703u, -30723},
    {15704u, -30676}, {15705u, -30627}, {15706u, -30578}, {15707u, -30529}, {15708u, -30479},
    {15709u, -30428}, {15710u, -30376}, {15711u, -30324}, {15712u, -30271}, {15713u, -30218},
    {15714u, -30164}, {15715u, -30109}, {15716u, -30054}, {15717u, -29998}, {15718u, -29942},
    {15719u, -29884}, {15720u, -29827}, {15721u, -29768}, {15722u, -29709}, {15723u, -29649},
    {15724u, -29588}, {15725u, -29527}, {15726u, -29465}, {15727u, -29402}, {15728u, -29339},
    {15729u, -29275}, {15730u, -29210}, {15731u, -29145}, {15732u, -29079}, {15733u, -29012},
    {15734u, -28944}, {15735u, -28876}, {15736u, -28807}, {15737u, -28737}, {15738u, -28667},
    {15739u, -28596}, {15740u, -28524}, {15741u, -28451}, {15742u, -28377}, {15743u, -28303},
    {15744u, -28228}, {15745u, -28152}, {15746u, -28076}, {15747u, -27998}, {15748u, -27920},
    {15749u, -27841}, {15750u, -27761}, {15751u, -27680}, {15752u, -27599}, {15753u, -27517},
    {15754u, -27433}, {15755u, -27349}, {15756u, -27264}, {15757u, -27179}, {15758u, -27092},
    {15759u, -27004}, {15760u, -26916}, {15761u, -26827}, {15762u, -26736}, {15763u, -26645},
    {15764u, -26553}, {15765u, -26460}, {15766u, -26366}, {15767u, -26271}, {15768u, -26175},
    {15769u, -26079}, {15770u, -25981}, {15771u, -25882}, {15772u, -25782}, {15773u, -25681},
    {15774u, -25579}, {15775u, -25476}, {15776u, -25372}, {15777u, -25267}, {15778u, -25161},
    {15779u, -25053}, {15780u, -24945}, {15781u, -24835}, {15782u, -24724}, {15783u, -24612},
    {15784u, -24499}, {15785u, -24385}, {15786u, -24270}, {15787u, -24153}, {15788u, -24035},
    {15789u, -23916}, {15790u, -23795}, {15791u, -23673}, {15792u, -23550}, {15793u, -23426},
    {15794u, -23300}, {15795u, -23172}, {15796u, -23044}, {15797u, -22914}, {15798u, -22782},
    {15799u, -22649}, {15800u, -22514}, {15801u, -22378}, {15802u, -22241}, {15803u, -22101},
    {15804u, -21960}, {15805u, -21818}, {15806u, -21673}, {15807u, -21527}, {15808u, -21380},
    {15809u, -21230}, {15810u, -21079}, {15811u, -20925}, {15812u, -20770}, {15813u, -20613},
    {15814u, -20454}, {15815u, -20293}, {15816u, -20129}, {15817u, -19964}, {15818u, -19796},
    {15819u, -19626}, {15820u, -19454}, {15821u, -19279}, {15822u, -19102}, {15823u, -18922},
    {15824u, -18740}, {15825u, -18555}, {15826u, -18367}, {15827u, -18177}, {15828u, -17983},
    {15829u, -17787}, {15830u, -17587}, {15831u, -17384}, {15832u, -17178}, {15833u, -16969},
    {15834u, -16755}, {15835u, -16538}, {15836u, -16317}, {15837u, -16092}, {15838u, -15863},
    {15839u, -15630}, {15840u, -15391}, {15841u, -15148}, {15842u, -14900}, {15843u, -14647},
    {15844u, -14388}, {15845u, -14123}, {15846u, -13852}, {15847u, -13574}, {15848u, -13289},
    {15849u, -12997}, {15850u, -12697}, {15851u, -12388}, {15852u, -12070}, {15853u, -11741},
    {15854u, -11402}, {15855u, -11051}, {15856u, -10687}, {15857u, -10309}, {15858u, -9914},
    {15859u, -9502},  {15860u, -9069},  {15861u, -8612},  {15862u, -8127},  {15863u, -7610},
    {15864u, -7052},  {15865u, -6444},  {15866u, -5769},  {15867u, -5001},  {15868u, -4087},
    {15869u, -2893},  {15871u, 2893},   {15872u, 4087},   {15873u, 5001},   {15874u, 5769},
    {15875u, 6444},   {15876u, 7052},   {15877u, 7610},   {15878u, 8127},   {15879u, 8612},
    {15880u, 9069},   {15881u, 9502},   {15882u, 9914},   {15883u, 10309},  {15884u, 10687},
    {15885u, 11051},  {15886u, 11402},  {15887u, 11741},  {15888u, 12070},  {15889u, 12388},
    {15890u, 12697},  {15891u, 12997},  {15892u, 13289},  {15893u, 13574},  {15894u, 13852},
    {15895u, 14123},  {15896u, 14388},  {15897u, 14647},  {15898u, 14900},  {15899u, 15148},
    {15900u, 15391},  {15901u, 15630},  {15902u, 15863},  {15903u, 16092},  {15904u, 16317},
    {15905u, 16538},  {15906u, 16755},  {15907u, 16969},  {15908u, 17178},  {15909u, 17384},
    {15910u, 17587},  {15911u, 17787},  {15912u, 17983},  {15913u, 18177},  {15914u, 18367},
    {15915u, 18555},  {15916u, 18740},  {15917u, 18922},  {15918u, 19102},  {15919u, 19279},
    {15920u, 19454},  {15921u, 19626},  {15922u, 19796},  {15923u, 19964},  {15924u, 20129},
    {15925u, 20293},  {15926u, 20454},  {15927u, 20613},  {15928u, 20770},  {15929u, 20925},
    {15930u, 21079},  {15931u, 21230},  {15932u, 21380},  {15933u, 21527},  {15934u, 21673},
    {15935u, 21818},  {15936u, 21960},  {15937u, 22101},  {15938u, 22241},  {15939u, 22378},
    {15940u, 22514},  {15941u, 22649},  {15942u, 22782},  {15943u, 22914},  {15944u, 23044},
    {15945u, 23172},  {15946u, 23300},  {15947u, 23426},  {15948u, 23550},  {15949u, 23673},
    {15950u, 23795},  {15951u, 23916},  {15952u, 24035},  {15953u, 24153},  {15954u, 24270},
    {15955u, 24385},  {15956u, 24499},  {15957u, 24612},  {15958u, 24724},  {15959u, 24835},
    {15960u, 24945},  {15961u, 25053},  {15962u, 25161},  {15963u, 25267},  {15964u, 25372},
    {15965u, 25476},  {15966u, 25579},  {15967u, 25681},  {15968u, 25782},  {15969u, 25882},
    {15970u, 25981},  {15971u, 26079},  {15972u, 26175},  {15973u, 26271},  {15974u, 26366},
    {15975u, 26460},  {15976u, 26553},  {15977u, 26645},  {15978u, 26736},  {15979u, 26827},
    {15980u, 26916},  {15981u, 27004},  {15982u, 27092},  {15983u, 27179},  {15984u, 27264},
    {15985u, 27349},  {15986u, 27433},  {15987u, 27517},  {15988u, 27599},  {15989u, 27680},
    {15990u, 27761},  {15991u, 27841},  {15992u, 27920},  {15993u, 27998},  {15994u, 28076},
    {15995u, 28152},  {15996u, 28228},  {15997u, 28303},  {15998u, 28377},  {15999u, 28451},
    {16000u, 28524},  {16001u, 28596},  {16002u, 28667},  {16003u, 28737},  {16004u, 28807},
    {16005u, 28876},  {16006u, 28944},  {16007u, 29012},  {16008u, 29079},  {16009u, 29145},
    {16010u, 29210},  {16011u, 29275},  {16012u, 29339},  {16013u, 29402},  {16014u, 29465},
    {16015u, 29527},  {16016u, 29588},  {16017u, 29649},  {16018u, 29709},  {16019u, 29768},
    {16020u, 29827},  {16021u, 29884},  {16022u, 29942},  {16023u, 29998},  {16024u, 30054},
    {16025u, 30109},  {16026u, 30164},  {16027u, 30218},  {16028u, 30271},  {16029u, 30324},
    {16030u, 30376},  {16031u, 30428},  {16032u, 30479},  {16033u, 30529},  {16034u, 30578},
    {16035u, 30627},  {16036u, 30676},  {16037u, 30723},  {16038u, 30771},  {16039u, 30817},
    {16040u, 30863},  {16041u, 30909},  {16042u, 30953},  {16043u, 30997},  {16044u, 31041},
    {16045u, 31084},  {16046u, 31126},  {16047u, 31168},  {16048u, 31209},  {16049u, 31250},
    {16050u, 31290},  {16051u, 31330},  {16052u, 31369},  {16053u, 31407},  {16054u, 31445},
    {16055u, 31482},  {16056u, 31519},  {16057u, 31555},  {16058u, 31590},  {16059u, 31625},
    {16060u, 31660},  {16061u, 31694},  {16062u, 31727},  {16063u, 31760},  {16064u, 31792},
    {16065u, 31824},  {16066u, 31855},  {16067u, 31885},  {16068u, 31915},  {16069u, 31945},
    {16070u, 31974},  {16071u, 32002},  {16072u, 32030},  {16073u, 32058},  {16074u, 32084},
    {16075u, 32111},  {16076u, 32136},  {16077u, 32162},  {16078u, 32186},  {16079u, 32211},
    {16080u, 32234},  {16081u, 32257},  {16082u, 32280},  {16083u, 32302},  {16084u, 32323},
    {16085u, 32345},  {16086u, 32365},  {16087u, 32385},  {16088u, 32404},  {16089u, 32423},
    {16090u, 32442},  {16091u, 32460},  {16092u, 32477},  {16093u, 32494},  {16094u, 32510},
    {16095u, 32526},  {16096u, 32542},  {16097u, 32557},  {16098u, 32571},  {16099u, 32585},
    {16100u, 32598},  {16101u, 32611},  {16102u, 32623},  {16103u, 32635},  {16104u, 32646},
    {16105u, 32657},  {16106u, 32667},  {16107u, 32677},  {16108u, 32686},  {16109u, 32695},
    {16110u, 32703},  {16111u, 32711},  {16112u, 32718},  {16113u, 32725},  {16114u, 32731},
    {16115u, 32737},  {16116u, 32742},  {16117u, 32747},  {16118u, 32751},  {16119u, 32755},
    {16120u, 32758},  {16121u, 32761},  {16122u, 32763},  {16123u, 32765},  {16124u, 32766},
    {16125u, 32767},  {16126u, 32767},  {16127u, 32767},
};

/* One device frame: the words the config owns, the algorithm's own slots and, where the loader
 * installs one, the serial-I/O tail window that follows them. */
static void dp4_guitar_amp2_run(dp4_guitar_amp2_state *state,
                                const dp4_guitar_amp2_config *config) {
  dp4_guitar_amp2_pass_state *esp = &state->esp;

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

  dp4_guitar_amp2_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_guitar_amp2_frame(dp4_guitar_amp2_state *state,
                                  const dp4_guitar_amp2_config *config,
                                  const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_guitar_amp2_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_guitar_amp2_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_guitar_amp2_state_init(dp4_guitar_amp2_state *state,
                                const dp4_guitar_amp2_config *config) {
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

DP4_PROCESS_DEFINE(guitar_amp2, dp4_guitar_amp2_frame)
