#include <bits/stdc++.h>
using namespace std;

// Simple two-pass assembler for the described .dmp -> .tis.
// Focus: translate opcodes msubleq/rsubleq/ldorst and data directive '.'
// Handle labels, '?' as current item address+1, unary minus, parentheses,
// addition/subtraction of terms, and label references. Expand msubleq short forms.

struct Token {
    enum Type { ID, NUMBER, COLON, SEMI, OPCODE, DOT, LP, RP, PLUS, MINUS, END } type;
    string text;
    long long value{};
};

struct Item { vector<string> labels; string expr; };
struct Line {
    string opcode; // "msubleq", "rsubleq", "ldorst", or "." or empty
    vector<Item> items; // items with optional labels
    vector<pair<string,size_t>> leadingLabels; // labels declared before opcode or items
    string raw; // for debug
};

// Trim helpers
static inline string ltrim(const string &s){ size_t i=0; while(i<s.size() && isspace((unsigned char)s[i])) ++i; return s.substr(i);} 
static inline string rtrim(const string &s){ size_t j=s.size(); while(j>0 && isspace((unsigned char)s[j-1])) --j; return s.substr(0,j);} 
static inline string trim(const string &s){ return rtrim(ltrim(s)); }

// Remove C++-style comments after //
static inline string strip_comment(const string &s){
    size_t p = s.find("//");
    if(p==string::npos) return s; else return s.substr(0,p);
}

// Split line by ';' keeping tokens per instruction/directive
static vector<string> split_semicolon(const string &s){
    vector<string> parts; string cur; int par=0; // keep parentheses groups intact
    for(size_t i=0;i<s.size();++i){
        char c=s[i];
        if(c=='(') par++;
        if(c==')' && par>0) par--;
        if(c==';' && par==0){ parts.push_back(cur); cur.clear(); }
        else cur.push_back(c);
    }
    if(!cur.empty()) parts.push_back(cur);
    return parts;
}

// Tokenizer for a small expression grammar
struct Lexer {
    string s; size_t i=0; 
    explicit Lexer(string s_): s(move(s_)){}
    void skip(){ while(i<s.size() && isspace((unsigned char)s[i])) ++i; }
    Token next(){
        skip();
        if(i>=s.size()) return {Token::END,"",0};
        char c=s[i];
        if(isalpha((unsigned char)c) || c=='_'){
            size_t j=i; j++; while(j<s.size() && (isalnum((unsigned char)s[j])||s[j]=='_')) j++;
            string id=s.substr(i,j-i); i=j;
            if(id=="msubleq"||id=="rsubleq"||id=="ldorst") return {Token::OPCODE,id,0};
            return {Token::ID,id,0};
        }
        if(isdigit((unsigned char)c)){
            size_t j=i; while(j<s.size() && isdigit((unsigned char)s[j])) j++;
            long long v=stoll(s.substr(i,j-i)); i=j; return {Token::NUMBER,"",v};
        }
        if(c==':'){ i++; return {Token::COLON,":",0}; }
        if(c==';'){ i++; return {Token::SEMI,";",0}; }
        if(c=='.'){ i++; return {Token::DOT,".",0}; }
        if(c=='('){ i++; return {Token::LP,"(",0}; }
        if(c==')'){ i++; return {Token::RP,")",0}; }
        if(c=='+'){ i++; return {Token::PLUS,"+",0}; }
        if(c=='-'){ i++; return {Token::MINUS,"-",0}; }
        // treat '?' as ID with name "?" for special handling
        if(c=='?'){ i++; return {Token::ID,"?",0}; }
        // commas are treated as whitespace separators
        if(c==','){ i++; return next(); }
        // otherwise treat as whitespace and skip
        i++; return next();
    }
};

// Parse a line into opcode + items + labels
static Line parse_line(const string &lineRaw){
    string s = trim(strip_comment(lineRaw));
    Line ln; ln.raw=s; if(s.empty()) return ln;
    // We parse leading labels like: label1: label2: opcode ...
    Lexer lex(s); Token t;
    vector<string> labels;
    // collect labels
    size_t posStart=0; // not used significantly
    while(true){
        size_t save_i = lex.i; t = lex.next();
        if(t.type==Token::ID){ Token t2 = lex.next(); if(t2.type==Token::COLON){ labels.push_back(t.text); continue; } else { lex.i = save_i; break; } }
        else break;
    }
    // opcode or '.'
    t = lex.next();
    if(t.type==Token::DOT){ ln.opcode = "."; }
    else if(t.type==Token::OPCODE){ ln.opcode = t.text; }
    else if(t.type==Token::END){
        // only labels on a line
        ln.opcode = "";
    } else {
        // Could be item-only? Treat as data directive '.' implicit? But spec indicates instruction lines have opcode.
        // We fallback to consider as '.' data-only line without leading '.' if items exist.
        if(t.type==Token::ID || t.type==Token::NUMBER || t.type==Token::LP || t.type==Token::MINUS){
            ln.opcode = "."; lex.i = lex.i - 0; // keep lexer where it is after reading the token; we'll rebuild items from remaining text
            // Reconstruct remaining text starting from current position
        } else {
            ln.opcode = ""; // unknown line, ignore
        }
    }
    // Save labels collected
    for(const auto &lb: labels) ln.leadingLabels.push_back({lb,0});
    // Collect items: split remaining text by whitespace tokens (items are space-separated in provided format)
    // then for each item, parse leading label: sequences, with the remainder as expression string
    // Get rest of string from current lexer position
    string rest = trim(s.substr(lex.i));
    if(!rest.empty()){
        stringstream ss(rest);
        string tok;
        while(ss>>tok){
            string itemStr = tok; // items generally single token like '?+2', 'inc:-1', '_main'
            // parse labels within itemStr
            Item it; 
            Lexer l2(itemStr); Token tt;
            while(true){ size_t save = l2.i; tt=l2.next(); if(tt.type==Token::ID){ Token t2=l2.next(); if(t2.type==Token::COLON){ it.labels.push_back(tt.text); continue; } else { l2.i = save; break; } } else break; }
            string expr = trim(itemStr.substr(l2.i));
            if(expr.empty() && !it.labels.empty()){
                // If no explicit expr after labels (e.g., "label:"), treat expression as "?" to at least place a cell; but spec likely always has expr
                expr = "?";
            }
            it.expr = expr;
            ln.items.push_back(move(it));
        }
    }
    return ln;
}

// Evaluate expression with symbol table and current item address
struct ExprParser {
    Lexer lex; Token t; unordered_map<string,long long> &sym; long long currentItemAddr;
    explicit ExprParser(string s, unordered_map<string,long long> &sym, long long cur): lex(move(s)), sym(sym), currentItemAddr(cur){ t=lex.next(); }
    void eat(Token::Type ty){ if(t.type!=ty) {/* best effort */} else t=lex.next(); }
    long long parseExpression(){ return parseAddSub(); }
    long long parseAddSub(){ long long v = parseTerm(); while(t.type==Token::PLUS || t.type==Token::MINUS){ auto op=t.type; t=lex.next(); long long rhs=parseTerm(); if(op==Token::PLUS) v+=rhs; else v-=rhs; } return v; }
    long long parseTerm(){
        if(t.type==Token::MINUS){ t=lex.next(); return -parseTerm(); }
        if(t.type==Token::LP){ t=lex.next(); long long v=parseAddSub(); eat(Token::RP); return v; }
        if(t.type==Token::NUMBER){ long long v=t.value; t=lex.next(); return v; }
        if(t.type==Token::ID){ string id=t.text; t=lex.next(); if(id=="?") return currentItemAddr+1; auto it=sym.find(id); if(it!=sym.end()) return it->second; // unknown -> 0 by default
            return 0; }
        // Fallback
        t=lex.next(); return 0;
    }
};

int main(){
    ios::sync_with_stdio(false); cin.tie(nullptr);
    // Read full stdin into a string, split by ';' into statements, process per line segments
    string input, line; string all;
    while(true){ string tmp; if(!getline(cin,tmp)) break; all += tmp; all += '\n'; }
    // Split by ';' into pseudo-lines, but we also keep original line breaks for labels; approach: split original by '\n', then use parser per line
    vector<string> rawLines; {
        stringstream ss(all); string l; while(getline(ss,l)){ rawLines.push_back(l); }
    }
    // First pass: parse lines and compute memory addresses assigned to each item; each item consumes one memory cell; instructions consume 1 for opcode + items count
    vector<Line> lines;
    for(const string &rl : rawLines){
        string s = strip_comment(rl);
        // Split by ';' to handle multiple instructions per line
        auto parts = split_semicolon(s);
        for(string p : parts){ p=trim(p); if(p.empty()) continue; Line ln = parse_line(p); lines.push_back(ln);}    
    }
    // Build symbol table: assign addresses as we walk
    unordered_map<string,long long> sym;
    long long pc=0; // memory cell index for next allocation
    struct Unit { string kind; size_t itemCount; size_t idxInLines; long long startAddr; };
    vector<Unit> units;
    for(size_t i=0;i<lines.size();++i){
        auto &ln = lines[i];
        // Determine item count per opcode
        size_t items = 0;
        string op = ln.opcode;
        if(op=="msubleq"||op=="rsubleq"||op=="ldorst"){ 
            items = ln.items.size();
            size_t finalItems = items;
            if(op=="msubleq"){ finalItems = 3; }
            long long start=pc; 
            for(auto &lb: ln.leadingLabels){ sym[lb.first]=start; }
            // Assign item labels to their corresponding parameter addresses
            for(size_t k=0;k<items;k++){
                long long addr = start + 1 + (long long)k;
                for(const auto &lab : ln.items[k].labels) sym[lab] = addr;
            }
            long long memUsed = 1 + (long long)finalItems;
            units.push_back({"inst", finalItems, i, start}); pc += memUsed; }
        else if(op=="."){
            // Data directive: doesn't consume opcode cell; only items
            long long start=pc; for(auto &lb: ln.leadingLabels){ sym[lb.first]=start; }
            for(size_t k=0;k<ln.items.size();++k){ long long addr = start + (long long)k; for(const auto &lab: ln.items[k].labels) sym[lab]=addr; }
            units.push_back({"data", ln.items.size(), i, start}); pc += ln.items.size();
        } else {
            // Only labels line: point labels to current pc
            for(auto &lb: ln.leadingLabels){ sym[lb.first]=pc; }
            units.push_back({"empty",0,i,pc});
        }
    }

    // Second pass: emit memory as vector<long long> size pc, fill sequentially
    vector<long long> mem; mem.reserve(pc);
    auto emit = [&](long long v){ mem.push_back(v); };
    // instruction opcode mapping
    auto opcodeOf = [&](const string &op)->int{ if(op=="msubleq") return 0; if(op=="rsubleq") return 1; if(op=="ldorst") return 2; return -1; };

    // Iterate again and fill
    long long curBase=0; size_t unitIdx=0;
    for(size_t i=0;i<lines.size();++i){
        auto &ln = lines[i]; auto &u = units[unitIdx]; (void)u;
        // Ensure unitIdx points to this line's unit
        while(unitIdx<units.size() && units[unitIdx].idxInLines<i) unitIdx++;
        if(unitIdx<units.size() && units[unitIdx].idxInLines==i) curBase = units[unitIdx].startAddr;
        if(ln.opcode=="msubleq"||ln.opcode=="rsubleq"||ln.opcode=="ldorst"){
            // Expand msubleq short forms: 1 arg -> A A ? ; 2 args -> A B ?
            vector<string> evalItems;
            if(ln.opcode=="msubleq"){
                if(ln.items.size()==1){ evalItems.push_back(ln.items[0].expr); evalItems.push_back(ln.items[0].expr); evalItems.push_back("?"); }
                else if(ln.items.size()==2){ evalItems.push_back(ln.items[0].expr); evalItems.push_back(ln.items[1].expr); evalItems.push_back("?"); }
                else { for(const auto &it: ln.items) evalItems.push_back(it.expr); }
            } else {
                for(const auto &it: ln.items) evalItems.push_back(it.expr);
            }
            emit(opcodeOf(ln.opcode));
            for(size_t k=0;k<evalItems.size();++k){
                long long curItemAddr = mem.size();
                ExprParser ep(evalItems[k], sym, curItemAddr);
                long long v = ep.parseExpression();
                emit(v);
            }
        } else if(ln.opcode=="."){
            for(size_t k=0;k<ln.items.size();++k){
                long long curItemAddr = mem.size();
                ExprParser ep(ln.items[k].expr, sym, curItemAddr);
                long long v = ep.parseExpression();
                emit(v);
            }
        } else {
            // labels only: nothing emitted
        }
    }

    // Output memory as space-separated with trailing space and newlines roughly after 4 per line to be readable
    // Spec sample shows each value followed by space and newline after groups of four, but not strictly required; we'll print all in one line with spaces and newlines after 4.
    for(size_t i=0;i<mem.size();++i){
        cout<<mem[i];
        if(i+1<mem.size()) cout<<" ";
        // Optional newline for readability every 4 cells
        // if((i%4)==3) cout<<"\n";
    }
    if(!mem.empty()) cout<<"\n";
    return 0;
}
