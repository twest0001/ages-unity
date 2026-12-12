// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The formula language: text -> syntax tree -> calc bytecode (ages_ability_calc.h),
// plus a reference evaluator with the same total-operation rules as the native VM.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Text;

namespace Ages.Ability
{
    public sealed class FormulaException : Exception
    {
        public readonly int Line, Column;
        public FormulaException(string message, int line, int column) : base($"line {line}, column {column}: {message}")
        {
            Line = line;
            Column = column;
        }
    }

    public enum FormulaOp
    {
        Number, Capture, SetByCaller, Input, Curve, HasTag,
        Add, Sub, Mul, Div, Min, Max, Neg, Abs, Floor, Ceil, Round, Sqrt, Pow, Clamp, Lerp,
        Lt, Le, Gt, Ge, Eq, Ne, And, Or, Not, If,
    }

    public sealed class FormulaNode
    {
        public FormulaOp Op;
        public float Value;          // Number
        public int Index;            // Capture index, input slot, tag set, power
        public uint Id;              // set-by-caller tag, curve row, tag
        public string Name;          // for messages
        public FormulaNode[] Args = Array.Empty<FormulaNode>();
    }

    public struct FormulaCapture : IEquatable<FormulaCapture>
    {
        public string Attribute;
        public bool FromSource;
        public int AttrCalc;         // 0 current, 1 base, 2 bonus
        public bool Snapshot;
        public bool Equals(FormulaCapture o) =>
            Attribute == o.Attribute && FromSource == o.FromSource && AttrCalc == o.AttrCalc && Snapshot == o.Snapshot;
        public override string ToString()
        {
            string s = (FromSource ? "Source." : "Target.") + Attribute;
            if (AttrCalc == 1) s = $"Base({s})";
            if (AttrCalc == 2) s = $"Bonus({s})";
            return Snapshot ? $"Snapshot({s})" : s;
        }
    }

    public sealed class FormulaStatement
    {
        public string Attribute;     // null: the returned value
        public int ModOp;
        public FormulaNode Value;
    }

    /// <summary>A parsed formula.</summary>
    public sealed class Formula
    {
        public int Purpose;
        public readonly List<FormulaCapture> Captures = new List<FormulaCapture>();
        public readonly List<FormulaStatement> Statements = new List<FormulaStatement>();
        public readonly List<string> Tags = new List<string>();
        public readonly List<string> CurveRows = new List<string>();

        // ---- lexer ----------------------------------------------------------

        enum T { End, Number, Ident, Text, Symbol, Newline }

        struct Token
        {
            public T Kind;
            public string Text;
            public float Number;
            public int Line, Column;
        }

        readonly List<Token> _tokens = new List<Token>();
        int _at, _depth;

        void Lex(string s)
        {
            int line = 1, col = 1, i = 0;
            while (i < s.Length)
            {
                char c = s[i];
                if (c == '\n' || c == ';')
                {
                    _tokens.Add(new Token { Kind = T.Newline, Text = "end of line", Line = line, Column = col });
                    if (c == '\n') { line++; col = 1; } else col++;
                    i++;
                    continue;
                }
                if (char.IsWhiteSpace(c)) { i++; col++; continue; }
                if (c == '#') { while (i < s.Length && s[i] != '\n') { i++; col++; } continue; }
                var tok = new Token { Line = line, Column = col };
                int start = i;
                if (char.IsDigit(c) || c == '.' && i + 1 < s.Length && char.IsDigit(s[i + 1]))
                {
                    while (i < s.Length && (char.IsDigit(s[i]) || s[i] == '.' || s[i] == 'e' || s[i] == 'E' ||
                                            (s[i] == '+' || s[i] == '-') && (s[i - 1] == 'e' || s[i - 1] == 'E'))) i++;
                    tok.Kind = T.Number;
                    tok.Text = s.Substring(start, i - start);
                    if (!float.TryParse(tok.Text, NumberStyles.Float, CultureInfo.InvariantCulture, out tok.Number) ||
                        float.IsInfinity(tok.Number))
                        throw new FormulaException($"'{tok.Text}' is not a number", line, col);
                }
                else if (char.IsLetter(c) || c == '_')
                {
                    while (i < s.Length && (char.IsLetterOrDigit(s[i]) || s[i] == '_')) i++;
                    tok.Kind = T.Ident;
                    tok.Text = s.Substring(start, i - start);
                }
                else if (c == '"' || c == '\'')
                {
                    i++;
                    while (i < s.Length && s[i] != c && s[i] != '\n') i++;
                    if (i >= s.Length || s[i] != c) throw new FormulaException("unterminated text", line, col);
                    tok.Kind = T.Text;
                    tok.Text = s.Substring(start + 1, i - start - 1);
                    i++;
                }
                else
                {
                    string two = i + 1 < s.Length ? s.Substring(i, 2) : "";
                    if (two == "<=" || two == ">=" || two == "==" || two == "!=") { tok.Text = two; i += 2; }
                    else if ("+-*/(),.<>=".IndexOf(c) >= 0) { tok.Text = c.ToString(); i++; }
                    else throw new FormulaException($"unexpected '{c}'", line, col);
                    tok.Kind = T.Symbol;
                }
                col += i - start;
                _tokens.Add(tok);
            }
            _tokens.Add(new Token { Kind = T.End, Text = "end of formula", Line = line, Column = col });
        }

        Token Peek => _tokens[_at];
        Token Next() => _tokens[_at++];
        FormulaException Error(string message) => new FormulaException(message, Peek.Line, Peek.Column);
        FormulaException ErrorAt(Token t, string message) => new FormulaException(message, t.Line, t.Column);

        bool Take(string symbol)
        {
            if (Peek.Kind != T.Symbol || Peek.Text != symbol) return false;
            _at++;
            return true;
        }

        bool Word(string word)
        {
            if (Peek.Kind != T.Ident || Peek.Text != word) return false;
            _at++;
            return true;
        }

        void Expect(string symbol)
        {
            if (!Take(symbol)) throw Error($"expected '{symbol}', found '{Peek.Text}'");
        }

        // ---- parser ----------------------------------------------------------

        static FormulaNode Node(FormulaOp op, params FormulaNode[] args) => new FormulaNode { Op = op, Args = args };

        FormulaNode Expr()
        {
            if (++_depth > 64) throw Error("the formula is nested too deeply");
            var left = And();
            while (Word("or")) left = Node(FormulaOp.Or, left, And());
            _depth--;
            return left;
        }

        FormulaNode And()
        {
            var left = NotExpr();
            while (Word("and")) left = Node(FormulaOp.And, left, NotExpr());
            return left;
        }

        FormulaNode NotExpr()
        {
            if (!Word("not")) return Compare();
            if (++_depth > 64) throw Error("the formula is nested too deeply");
            var n = Node(FormulaOp.Not, NotExpr());
            _depth--;
            return n;
        }

        FormulaNode Compare()
        {
            var left = Sum();
            if (Take("<=")) return Node(FormulaOp.Le, left, Sum());
            if (Take(">=")) return Node(FormulaOp.Ge, left, Sum());
            if (Take("==")) return Node(FormulaOp.Eq, left, Sum());
            if (Take("!=")) return Node(FormulaOp.Ne, left, Sum());
            if (Take("<")) return Node(FormulaOp.Lt, left, Sum());
            if (Take(">")) return Node(FormulaOp.Gt, left, Sum());
            return left;
        }

        FormulaNode Sum()
        {
            var left = Product();
            while (true)
            {
                if (Take("+")) left = Node(FormulaOp.Add, left, Product());
                else if (Take("-")) left = Node(FormulaOp.Sub, left, Product());
                else return left;
            }
        }

        FormulaNode Product()
        {
            var left = Unary();
            while (true)
            {
                if (Take("*")) left = Node(FormulaOp.Mul, left, Unary());
                else if (Take("/")) left = Node(FormulaOp.Div, left, Unary());
                else return left;
            }
        }

        FormulaNode Unary()
        {
            if (!Take("-")) return Primary();
            if (++_depth > 64) throw Error("the formula is nested too deeply");
            var n = Node(FormulaOp.Neg, Unary());
            _depth--;
            return n;
        }

        string AttributeName()
        {
            if (Peek.Kind != T.Ident) throw Error($"expected an attribute name, found '{Peek.Text}'");
            return Next().Text;
        }

        string Quoted()
        {
            if (Peek.Kind != T.Text) throw Error($"expected \"text\", found '{Peek.Text}'");
            return Next().Text;
        }

        FormulaNode CaptureNode(bool fromSource, int attrCalc, bool snapshot)
        {
            Expect(".");
            var c = new FormulaCapture { Attribute = AttributeName(), FromSource = fromSource, AttrCalc = attrCalc, Snapshot = snapshot };
            int i = Captures.IndexOf(c);
            if (i < 0)
            {
                if (Captures.Count >= AgesAbilityCalcH.AGES_AB_CALC_MAX_CAPTURES) throw Error("too many different captures (16)");
                i = Captures.Count;
                Captures.Add(c);
            }
            return new FormulaNode { Op = FormulaOp.Capture, Index = i, Name = c.ToString() };
        }

        /// <summary>Source.X / Target.X, for Base(), Bonus() and Snapshot().</summary>
        FormulaNode CaptureOperand(int attrCalc, bool snapshot)
        {
            if (Word("Source")) return CaptureNode(true, attrCalc, snapshot);
            if (Word("Target")) return CaptureNode(false, attrCalc, snapshot);
            if (!snapshot && attrCalc == 0) throw Error("expected Source or Target");
            throw Error($"expected Source or Target, found '{Peek.Text}'");
        }

        FormulaNode Input(int slot, string name) => new FormulaNode { Op = FormulaOp.Input, Index = slot, Name = name };

        FormulaNode Call(FormulaOp op, int args)
        {
            Expect("(");
            var list = new FormulaNode[args];
            for (int i = 0; i < args; i++)
            {
                if (i > 0) Expect(",");
                list[i] = Expr();
            }
            Expect(")");
            return new FormulaNode { Op = op, Args = list };
        }

        FormulaNode Primary()
        {
            var t = Peek;
            if (t.Kind == T.Number)
            {
                Next();
                return new FormulaNode { Op = FormulaOp.Number, Value = t.Number };
            }
            if (Take("("))
            {
                var inner = Expr();
                Expect(")");
                return inner;
            }
            if (t.Kind != T.Ident) throw Error($"expected a value, found '{t.Text}'");
            Next();
            switch (t.Text)
            {
                case "Source": return CaptureNode(true, 0, false);
                case "Target": return CaptureNode(false, 0, false);
                case "Base":
                case "Bonus":
                {
                    Expect("(");
                    var c = CaptureOperand(t.Text == "Base" ? 1 : 2, false);
                    Expect(")");
                    return c;
                }
                case "Snapshot":
                {
                    Expect("(");
                    int calc = Word("Base") ? 1 : Word("Bonus") ? 2 : 0;
                    if (calc != 0) Expect("(");
                    var c = CaptureOperand(calc, true);
                    if (calc != 0) Expect(")");
                    Expect(")");
                    return c;
                }
                case "Level": return Input(AgesAbilityCalcH.AGES_AB_IN_LEVEL, t.Text);
                case "Stacks": return Input(AgesAbilityCalcH.AGES_AB_IN_STACKS, t.Text);
                case "AbilityLevel": return Input(AgesAbilityCalcH.AGES_AB_IN_ABILITY_LEVEL, t.Text);
                case "Duration": return Input(AgesAbilityCalcH.AGES_AB_IN_DURATION, t.Text);
                case "Period": return Input(AgesAbilityCalcH.AGES_AB_IN_PERIOD, t.Text);
                case "Meta":
                    if (Purpose != AgesAbilityCalcH.AGES_AB_CALC_META_RULE) throw ErrorAt(t, "Meta is only known in a meta rule");
                    return Input(AgesAbilityCalcH.AGES_AB_IN_META, t.Text);
                case "Random":
                    Expect("(");
                    Expect(")");
                    return Input(AgesAbilityCalcH.AGES_AB_IN_RANDOM, t.Text);
                case "SetByCaller":
                {
                    Expect("(");
                    string tag = Quoted();
                    Expect(")");
                    Tags.Add(tag);
                    return new FormulaNode { Op = FormulaOp.SetByCaller, Id = AgesTagId.Of(tag), Name = tag };
                }
                case "Curve":
                {
                    Expect("(");
                    string row = Quoted();
                    Expect(",");
                    var x = Expr();
                    Expect(")");
                    CurveRows.Add(row);
                    return new FormulaNode { Op = FormulaOp.Curve, Id = AgesCore.NameId(row), Name = row, Args = new[] { x } };
                }
                case "HasTag":
                {
                    Expect("(");
                    int set = Word("Source") ? AgesAbilityCalcH.AGES_AB_TAGS_OF_SOURCE
                        : Word("Target") ? AgesAbilityCalcH.AGES_AB_TAGS_OF_TARGET
                        : Word("Spec") ? AgesAbilityCalcH.AGES_AB_TAGS_OF_SPEC
                        : throw Error("expected Source, Target or Spec");
                    Expect(",");
                    string tag = Quoted();
                    Expect(")");
                    Tags.Add(tag);
                    return new FormulaNode { Op = FormulaOp.HasTag, Index = set, Id = AgesTagId.Of(tag), Name = tag };
                }
                case "min": return Call(FormulaOp.Min, 2);
                case "max": return Call(FormulaOp.Max, 2);
                case "clamp": return Call(FormulaOp.Clamp, 3);
                case "lerp": return Call(FormulaOp.Lerp, 3);
                case "abs": return Call(FormulaOp.Abs, 1);
                case "floor": return Call(FormulaOp.Floor, 1);
                case "ceil": return Call(FormulaOp.Ceil, 1);
                case "round": return Call(FormulaOp.Round, 1);
                case "sqrt": return Call(FormulaOp.Sqrt, 1);
                case "if": return Call(FormulaOp.If, 3);
                case "pow":
                {
                    Expect("(");
                    var x = Expr();
                    Expect(",");
                    bool negative = Take("-");
                    var e = Peek;
                    if (e.Kind != T.Number || e.Number != Math.Floor(e.Number) || e.Number > 32767)
                        throw Error("the power must be a whole number");
                    Next();
                    Expect(")");
                    return new FormulaNode { Op = FormulaOp.Pow, Index = (int)(negative ? -e.Number : e.Number), Args = new[] { x } };
                }
            }
            throw ErrorAt(t, $"unknown name '{t.Text}'");
        }

        static readonly string[] s_ModOps = { "Add", "Mul", "Div", "Override", "MulCompound", "AddFinal" };

        /// <summary>Parses <paramref name="text"/> for a purpose (AGES_AB_CALC_*).</summary>
        public static Formula Parse(string text, int purpose)
        {
            var f = new Formula { Purpose = purpose };
            f.Lex(text ?? "");
            bool lines = purpose == AgesAbilityCalcH.AGES_AB_CALC_EXECUTION || purpose == AgesAbilityCalcH.AGES_AB_CALC_META_RULE;
            while (true)
            {
                while (f.Peek.Kind == T.Newline) f.Next();
                if (f.Peek.Kind == T.End) break;
                if (lines)
                {
                    if (!f.Word("Mod")) throw f.Error("expected a line like  Mod(Health, Add) = expression");
                    f.Expect("(");
                    var s = new FormulaStatement { Attribute = f.AttributeName() };
                    f.Expect(",");
                    var op = f.Peek;
                    s.ModOp = Array.IndexOf(s_ModOps, f.AttributeName());
                    if (s.ModOp < 0) throw f.ErrorAt(op, "the operation is one of " + string.Join(", ", s_ModOps));
                    f.Expect(")");
                    f.Expect("=");
                    s.Value = f.Expr();
                    f.Statements.Add(s);
                }
                else
                {
                    if (f.Statements.Count > 0) throw f.Error("a value formula is a single expression");
                    f.Statements.Add(new FormulaStatement { Value = f.Expr() });
                }
                if (f.Peek.Kind != T.Newline && f.Peek.Kind != T.End) throw f.Error($"unexpected '{f.Peek.Text}'");
            }
            if (f.Statements.Count == 0) throw f.Error("the formula is empty");
            if (f.Statements.Count > AgesAbilityH.AGES_AB_CALC_MAX_OUT_MODS)
                throw f.Error($"at most {AgesAbilityH.AGES_AB_CALC_MAX_OUT_MODS} Mod lines");
            return f;
        }

        // ---- code generation -------------------------------------------------

        public readonly struct Compiled
        {
            public readonly AgesAbCalcInstr[] Code;
            public readonly AgesAbCalcCapture[] Captures;
            public readonly uint MaxStack;
            public Compiled(AgesAbCalcInstr[] code, AgesAbCalcCapture[] captures, uint maxStack)
            {
                Code = code;
                Captures = captures;
                MaxStack = maxStack;
            }
        }

        public Compiled Compile()
        {
            var code = new List<AgesAbCalcInstr>();
            int depth = 0, max = 0;

            void Emit(int op, int delta, byte a = 0, ushort b = 0, uint imm = 0)
            {
                code.Add(new AgesAbCalcInstr { op = (byte)op, a = a, b = b, imm = imm });
                depth += delta;
                if (depth > max) max = depth;
            }

            void Gen(FormulaNode n)
            {
                foreach (var arg in n.Args) Gen(arg);
                switch (n.Op)
                {
                    case FormulaOp.Number: Emit(AgesAbilityCalcH.AGES_AB_OP_PUSH, 1, imm: Bits(n.Value)); break;
                    case FormulaOp.Capture: Emit(AgesAbilityCalcH.AGES_AB_OP_CAPTURE, 1, a: (byte)n.Index); break;
                    case FormulaOp.SetByCaller: Emit(AgesAbilityCalcH.AGES_AB_OP_SBC, 1, imm: n.Id); break;
                    case FormulaOp.Input: Emit(AgesAbilityCalcH.AGES_AB_OP_INPUT, 1, a: (byte)n.Index); break;
                    case FormulaOp.Curve: Emit(AgesAbilityCalcH.AGES_AB_OP_CURVE, 0, imm: n.Id); break;
                    case FormulaOp.HasTag: Emit(AgesAbilityCalcH.AGES_AB_OP_HAS_TAG, 1, a: (byte)n.Index, imm: n.Id); break;
                    case FormulaOp.Add: Emit(AgesAbilityCalcH.AGES_AB_OP_ADD, -1); break;
                    case FormulaOp.Sub: Emit(AgesAbilityCalcH.AGES_AB_OP_SUB, -1); break;
                    case FormulaOp.Mul: Emit(AgesAbilityCalcH.AGES_AB_OP_MUL, -1); break;
                    case FormulaOp.Div: Emit(AgesAbilityCalcH.AGES_AB_OP_DIV, -1); break;
                    case FormulaOp.Min: Emit(AgesAbilityCalcH.AGES_AB_OP_MIN, -1); break;
                    case FormulaOp.Max: Emit(AgesAbilityCalcH.AGES_AB_OP_MAX, -1); break;
                    case FormulaOp.Neg: Emit(AgesAbilityCalcH.AGES_AB_OP_NEG, 0); break;
                    case FormulaOp.Abs: Emit(AgesAbilityCalcH.AGES_AB_OP_ABS, 0); break;
                    case FormulaOp.Floor: Emit(AgesAbilityCalcH.AGES_AB_OP_FLOOR, 0); break;
                    case FormulaOp.Ceil: Emit(AgesAbilityCalcH.AGES_AB_OP_CEIL, 0); break;
                    case FormulaOp.Round: Emit(AgesAbilityCalcH.AGES_AB_OP_ROUND, 0); break;
                    case FormulaOp.Sqrt: Emit(AgesAbilityCalcH.AGES_AB_OP_SQRT, 0); break;
                    case FormulaOp.Pow: Emit(AgesAbilityCalcH.AGES_AB_OP_POWI, 0, b: unchecked((ushort)(short)n.Index)); break;
                    case FormulaOp.Clamp: Emit(AgesAbilityCalcH.AGES_AB_OP_CLAMP, -2); break;
                    case FormulaOp.Lerp: Emit(AgesAbilityCalcH.AGES_AB_OP_LERP, -2); break;
                    case FormulaOp.Lt: Emit(AgesAbilityCalcH.AGES_AB_OP_LT, -1); break;
                    case FormulaOp.Le: Emit(AgesAbilityCalcH.AGES_AB_OP_LE, -1); break;
                    case FormulaOp.Gt: Emit(AgesAbilityCalcH.AGES_AB_OP_GT, -1); break;
                    case FormulaOp.Ge: Emit(AgesAbilityCalcH.AGES_AB_OP_GE, -1); break;
                    case FormulaOp.Eq: Emit(AgesAbilityCalcH.AGES_AB_OP_EQ, -1); break;
                    case FormulaOp.Ne: Emit(AgesAbilityCalcH.AGES_AB_OP_NE, -1); break;
                    case FormulaOp.And: Emit(AgesAbilityCalcH.AGES_AB_OP_AND, -1); break;
                    case FormulaOp.Or: Emit(AgesAbilityCalcH.AGES_AB_OP_OR, -1); break;
                    case FormulaOp.Not: Emit(AgesAbilityCalcH.AGES_AB_OP_NOT, 0); break;
                    case FormulaOp.If: Emit(AgesAbilityCalcH.AGES_AB_OP_SELECT, -2); break;
                }
            }

            foreach (var s in Statements)
            {
                Gen(s.Value);
                if (s.Attribute == null) Emit(AgesAbilityCalcH.AGES_AB_OP_RETURN, -1);
                else Emit(AgesAbilityCalcH.AGES_AB_OP_OUT_MOD, -1, a: (byte)s.ModOp, imm: AgesCore.NameId(s.Attribute));
            }
            if (code.Count > AgesAbilityCalcH.AGES_AB_CALC_MAX_CODE)
                throw new FormulaException($"the formula needs {code.Count} instructions; the limit is {AgesAbilityCalcH.AGES_AB_CALC_MAX_CODE}", 1, 1);
            if (max > AgesAbilityCalcH.AGES_AB_CALC_MAX_STACK)
                throw new FormulaException($"the formula is nested too deeply for the evaluator (stack {max}, limit {AgesAbilityCalcH.AGES_AB_CALC_MAX_STACK})", 1, 1);

            var captures = new AgesAbCalcCapture[Captures.Count];
            for (int i = 0; i < captures.Length; i++)
                captures[i] = new AgesAbCalcCapture
                {
                    attribute = AgesCore.NameId(Captures[i].Attribute),
                    source = Captures[i].FromSource ? 0 : 1,
                    attr_calc = Captures[i].AttrCalc,
                    flags = Captures[i].Snapshot ? AgesAbilityCalcH.AGES_AB_CALC_CAPTURE_SNAPSHOT : 0u,
                };
            return new Compiled(code.ToArray(), captures, (uint)max);
        }

        static unsafe uint Bits(float v) => *(uint*)&v;

        // ---- reference evaluation --------------------------------------------

        /// <summary>Values a formula reads. Missing values are 0, as in the library.</summary>
        public sealed class Inputs
        {
            public Func<FormulaCapture, float> Capture = _ => 0;
            public Func<uint, float> SetByCaller = _ => 0;
            public Func<int, float> Input = _ => 0;
            public Func<uint, float, float> Curve = (_, x) => x;
            /// <summary>(AGES_AB_TAGS_OF_*, tag id) -> present, parents included.</summary>
            public Func<int, uint, bool> HasTag = (_, __) => false;
        }

        // Mono may keep float arithmetic in double precision; every result is cast back.
        static float Finite(float v) => float.IsNaN(v) || float.IsInfinity(v) ? 0f : v;

        float Eval(FormulaNode n, Inputs inputs)
        {
            float a = n.Args.Length > 0 ? Eval(n.Args[0], inputs) : 0;
            float b = n.Args.Length > 1 ? Eval(n.Args[1], inputs) : 0;
            float c = n.Args.Length > 2 ? Eval(n.Args[2], inputs) : 0;
            switch (n.Op)
            {
                case FormulaOp.Number: return Finite(n.Value);
                case FormulaOp.Capture: return Finite(inputs.Capture(Captures[n.Index]));
                case FormulaOp.SetByCaller: return Finite(inputs.SetByCaller(n.Id));
                case FormulaOp.Input: return Finite(inputs.Input(n.Index));
                case FormulaOp.Curve: return Finite(inputs.Curve(n.Id, a));
                case FormulaOp.HasTag: return inputs.HasTag(n.Index, n.Id) ? 1 : 0;
                case FormulaOp.Add: return Finite((float)(a + b));
                case FormulaOp.Sub: return Finite((float)(a - b));
                case FormulaOp.Mul: return Finite((float)(a * b));
                case FormulaOp.Div: return Math.Abs(b) < 1e-8f ? 0 : Finite((float)(a / b));
                case FormulaOp.Min: return Finite(a < b ? a : b);
                case FormulaOp.Max: return Finite(a > b ? a : b);
                case FormulaOp.Neg: return -a;
                case FormulaOp.Abs: return Math.Abs(a);
                case FormulaOp.Floor: return (float)Math.Floor(a);
                case FormulaOp.Ceil: return (float)Math.Ceiling(a);
                case FormulaOp.Round:
                {
                    float v = Math.Abs(a), r = (float)Math.Floor(v);
                    if ((float)(v - r) >= 0.5f) r = (float)(r + 1f);
                    return a < 0 || a == 0 && 1f / a < 0 ? -r : r;
                }
                case FormulaOp.Sqrt: return a > 0 ? (float)Math.Sqrt(a) : 0;
                case FormulaOp.Pow:
                {
                    uint k = (uint)Math.Abs(n.Index);
                    float x = a, r = 1;
                    while (k != 0)
                    {
                        if ((k & 1) != 0) r = (float)(r * x);
                        x = (float)(x * x);
                        k >>= 1;
                    }
                    if (n.Index < 0) r = r != 0 ? (float)(1f / r) : 0;
                    return Finite(r);
                }
                case FormulaOp.Clamp:
                {
                    float x = a;
                    if (x < b) x = b;
                    if (x > c) x = c;
                    return x;
                }
                case FormulaOp.Lerp: return Finite((float)(a + (float)((float)(b - a) * c)));
                case FormulaOp.Lt: return a < b ? 1 : 0;
                case FormulaOp.Le: return a <= b ? 1 : 0;
                case FormulaOp.Gt: return a > b ? 1 : 0;
                case FormulaOp.Ge: return a >= b ? 1 : 0;
                case FormulaOp.Eq: return a == b ? 1 : 0;
                case FormulaOp.Ne: return a != b ? 1 : 0;
                case FormulaOp.And: return a != 0 && b != 0 ? 1 : 0;
                case FormulaOp.Or: return a != 0 || b != 0 ? 1 : 0;
                case FormulaOp.Not: return a == 0 ? 1 : 0;
                case FormulaOp.If: return a != 0 ? b : c;
            }
            return 0;
        }

        /// <summary>The value of a MAGNITUDE or CAN_APPLY formula.</summary>
        public float Evaluate(Inputs inputs) => Eval(Statements[0].Value, inputs);

        /// <summary>The modifiers an EXECUTION or META_RULE formula would emit.</summary>
        public List<(string attribute, int op, float magnitude)> EvaluateMods(Inputs inputs)
        {
            var list = new List<(string, int, float)>();
            foreach (var s in Statements) list.Add((s.Attribute, s.ModOp, Eval(s.Value, inputs)));
            return list;
        }

        /// <summary>One-line description for inspectors.</summary>
        public string Describe(Compiled c)
        {
            var s = new StringBuilder().Append(c.Code.Length).Append(" instructions, stack ").Append(c.MaxStack);
            if (Captures.Count > 0) s.Append(" · captures: ").Append(string.Join(", ", Captures));
            return s.ToString();
        }
    }
}
