module controller(input logic clk, rst_n, en, ready, input logic [1:0] op);
    typedef enum logic [1:0] { IDLE, RUN, ERR } state_t;
    state_t cs, ns;
    always_ff @(posedge clk or negedge rst_n) begin
        if (rst_n) begin
            if (op == 2'b11) cs <= ERR;
            else cs <= ns;
        end else begin
            cs <= IDLE;
        end
    end
    always_comb begin
        ns = cs;
        case (cs)
            IDLE: begin
                if (en) begin
                    if (ready) ns = RUN;
                end else ns = ERR;
            end
            RUN: begin
                case (op)
                    2'd0: ns = IDLE;
                    default: ns = RUN;
                endcase
                if (!ready) ns = ERR;
            end
            ERR: ns = IDLE;
            default: ns = IDLE;
        endcase
    end
endmodule
